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
- [x] Banded rasterizer, up to 16 threads (`BandPool`, `NTR_3D_THREADS`), the same image with any number
- [x] Z/W-buffer, the seven texture formats (cache in `decode_textures`), modulate/decal/toon/highlight/shadow,
  translucency, alpha test, polygon ID, edge marking, fog and the DS's AA. The AA blends a partly covered edge
  pixel with what lay under it; an anti-aliased opaque polygon also draws the pixels just outside its outline (up
  to half a native pixel) over another opaque polygon at the same depth, so the seam two polygons share is a mix
  of both and never shows the layers below (thin dark lines along the ground's triangles otherwise, worst at 2×
  and up; `test_ie2_ground_seams.py`)
- [x] Internal resolution from 1× to 10× (`resolution_3d`, `NTR_3D_SCALE`, `kMax3dScale`); the game reads
  `g_native` and the window uses the large frame (`gpu3d_hi_row_color/alpha`)
- [x] 2D + 3D composition on the CPU (`runtime/src/gpu2d.cpp`), 2D layers stretched
- [x] Presentation through SDL_Renderer (`host.cpp`: `SDL_UpdateTexture` + `SDL_RenderTexture`), `nearest`/`linear`
  filter, ImGui through `imgui_impl_sdlrenderer3`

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
- [x] `sharp` filter (sharp-bilinear: integer nearest upscaling into a render target, then linear up to the screen
  size), without a shader, on any API
- [x] `lcd` filter: `sharp` with the DS screen grid multiplied on top (one cell per DS pixel)
- [x] Option in the launcher and the pause menu (Video → Graphics API, Upscaling filter); the API applies when the
  game opens
- [x] **Done when:** window captures come out the same with the default renderer and with SDL_GPU. On Windows,
  with `nearest` and with `lcd`, D3D11, SDL_GPU/D3D12 and SDL_GPU/Vulkan gave pixel-identical images. WSL2 has no
  Vulkan driver and the fallback to OpenGL worked
- [x] `[video] vsync = auto|on|off` (1.7.c-16, the picture judders or tears while it scrolls, mostly in
  borderless full screen). See "Presentation and pacing" below
- [ ] Metal: on macOS (roadmap 2.7.c) `auto` already takes SDL_GPU on Metal; the shader passes (anti-aliasing,
  FSR 1) need MSL versions of the shaders and stay off there until then
- [ ] Decide whether `auto` should prefer SDL_GPU, after more players test `vulkan` and `d3d12`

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
`opengl` only (2 refreshes per frame); 75 or 144 Hz keep the DS clock (`on`: with vsync, a frame shown twice now and
then, no tearing). The pause menu and the pause screen stop sleeping 16 ms after a present that waited.

Not checked on a real display yet (this was written without a GPU): that each API's present waits as modelled
(the pacer counts a present of 0.5 ms or more ending near its deadline as a wait), and the `[pacing]` line
(`NTR_PACING_LOG`) on Windows in full screen.

## Phase 1 — Post-processing over the software image

Full-screen passes over the screens, without touching the rasterizer. They need neither depth nor motion vectors.

- [x] 3D mask in the frame's alpha byte (`gpu2d.cpp`: 0xFF where the 3D is the top layer, 0 elsewhere), so the
  passes do not blur the HUD and the 2D text. In this game part of the HUD is 3D (the field backpack) and is in
  the mask
- [x] FXAA (`runtime/shaders/fxaa.frag.hlsl`), one pass per screen at the frame size, before the upscaling filter.
  Vulkan and D3D12 give the same image (0.001% of the pixels differ, from rounding)
- [ ] Decide whether FXAA stays: the game's textures are pixel art, and it takes the texel steps for aliasing and
  softens the characters. Even with subpixel 0.25 and threshold 0.166 the loss shows. SMAA now does the same job
  with smoother geometry edges
- [x] SMAA 1x (`runtime/shaders/smaa_edges`, `smaa_weights` and `smaa_blend.frag.hlsl` over the unmodified
  `smaa/SMAA.hlsl` from iryoku/smaa, MIT, high preset): luma edges, blending weights (with the area and search
  textures, embedded in `shaders_embedded.h`) and blending, one set per screen at the frame size. An edge only
  counts between two pixels of the mask, so the 2D is never blended. Vulkan and D3D12 give identical images. On
  the field it smooths the field lines, the slanted wall and the shadow better than FXAA; it also softens the
  characters' pixel art about as much as FXAA does
- [x] FSR 1 (EASU + RCAS, `runtime/shaders/easu.frag.hlsl` and `rcas.frag.hlsl`, from AMD's FidelityFX FSR 1, MIT):
  each place where a screen shows is upscaled to the pixels it takes in the window, instead of the filter. Only the
  3D of the mask goes through EASU and RCAS; the 2D goes through sharp bilinear. Places smaller than the frame (the
  small screens of the wide layout with the 3D above 2×) keep the filter. Vulkan and D3D12 give the same image
- [ ] Decide what to do with FSR 1 on the textures: like FXAA, it was made for natural images; on pixel art it
  rounds the blocks (an oil-painting look on faces). It improves the geometry edges
- [ ] Sharpening (CAS) alone
- [x] Own shaders through SDL_Renderer's `SDL_GPURenderState` over SDL_GPU, in HLSL, kept precompiled in
  `runtime/src/shaders_embedded.h` (`tools/shaders.py`), so the player's PC needs no shader compiler. SPIR-V by
  glslc, DXIL by dxc (`~/tools/dxc-*/bin/dxc`). The fragment shader inputs are `TEXCOORD0` (colour) and
  `TEXCOORD1` (uv), as in SDL's vertex shader
- [x] `[video] post_aa = off|fxaa|smaa`, in the launcher and the pause menu (Video → Anti-aliasing). With `d3d11` or
  `opengl` (or `auto` without SDL_GPU), the log says the pass stayed off
- [x] `[video] upscaler = off|fsr1`, in the launcher and the pause menu (Video → 3D upscaling); FXAA or SMAA may
  come first (they keep the mask in the alpha)
- [x] `post_aa = smaa`
- [x] 3D polygons drawn like 2D sprites (textured, the same w at every vertex, the texture straight with each texel
  on 1 to 4 whole native pixels: characters on the field maps, portraits, text boxes and menus the game draws in
  3D) stay out of the 3D mask of the enlarged picture (`gpu3d_hi_row_sprite`) and of `smooth_textures`: FSR 1,
  FXAA and SMAA leave their pixel art sharp (roadmap 1.7.c-20, 1.7.c-21)
- [x] Display page of the pause menu (the launcher no longer has it: each setting in one place): the 3D
  resolution, the scaling filter (dimmed while FSR 1 replaces it), the graphics API, anti-aliasing and 3D
  upscaling. Until 2026-12, the launcher's Video page hid some of them under "Advanced settings"
  (`[ui] video_advanced`, gone). Under the anti-aliasing and upscaling dropdowns, a short
  note on the option chosen. Anti-aliasing and FSR 1 can only be chosen with `auto`, `vulkan` or `d3d12`; choosing
  `d3d11` or `opengl` turns them off. Until 0.1.60, `auto` was SDL's default renderer, so the two stayed off
  without a word for players who never touched the API (1.7.c-11)

## Phase 2 — 3D rasterizer on the GPU

The geometry engine stays on the CPU; only rasterization goes to the GPU.

- [ ] `[video] renderer = software|gpu` and `NTR_RENDERER`
- [ ] Polygons and vertices of `SWAP_BUFFERS` sent to the GPU every frame
- [ ] Z and W depth with the `depth_value` formula, with the "equal" test and the DS's tolerance
- [ ] Textures decoded to RGBA8 on upload, reusing the `decode_textures` cache; invalidate when the texture or
  palette VRAM changes
- [ ] Repeat/flip/clamp in the shader
- [ ] Modulate, decal, toon and highlight in the fragment shader (toon table in a uniform)
- [ ] Translucency in the game's submission order (`SWAP_BUFFERS` sort mode), optional depth update
- [ ] Alpha test
- [ ] Polygon ID and flags (opaque, edge, AA) in an integer attachment (R8UI), like the `kEdge`/`kAntialias` planes
- [ ] Shadow polygons through the stencil (the mask with ID 0 marks; the shadow draws where marked and the ID
  differs)
- [ ] Edge marking, fog and the DS's AA as full-screen passes, with the same logic as the software
- [ ] Wireframe (alpha 0) and clear colour/depth
- [ ] Native 256×192 3D back to the CPU by asynchronous readback (one frame late, as on the hardware); the large
  image never comes back
- [ ] 2D + 3D composition on the GPU (2D layers as a native texture, with per-pixel priority and blending)
- [ ] `NTR_GPU_COMPARE=1`: render with both backends and log the difference per frame
- [ ] Reference scenes by savestate (field, match, menus, techniques with effects) within tolerance at 1×
- [ ] Savestate, rewind and fast forward checked
- [ ] DS screen capture (transitions) checked scene by scene with the readback delay
- [ ] Scale above 10× without CPU cost
- [ ] Optional: `color_depth = ds|full` (8 bits per channel, less banding in the fog and the translucency)
- [ ] Optional: `texture_filter = off|bilinear|anisotropic` (the DS does not filter; the software renderer already
  has `smooth_textures`, bilinear)
- [ ] An open path for the mods' high-resolution textures (the software renderer already draws them: `hd/textures/`
  in [`MODS.md`](../modding/MODS.md), "HD textures")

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
- [ ] Out of scope: frame generation. The logic runs locked at 60 Hz and extra frames would only add latency.

## Widescreen (`video.widescreen`)

Experimental, `auto` by default (since 2026-12-10). One setting, `[video] widescreen = auto | 16:9 | 21:9 | off`
("Widescreen" in the pause menu's Display page; `auto` picks `21:9` on a display at least 2.05 times as wide as
it is high, `16:9` from 1.5 times (16:9, 16:10, 3:2), `off` below (4:3, 5:4), again when the window changes
display or a display changes mode: `host.cpp`, `auto_widescreen`), gives the window its shape and widens the 3D at once: one screen large in a 16:9 or 21:9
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

**What the renderer does instead** (`gpu3d.cpp`, `gpu3d_set_widescreen`): the frame gets 42 (16:9, 340×192) or
96 (21:9, 448×192) more native columns on each side. For a viewport as wide as the screen, polygons are clipped
against left and right planes moved out by the same ratio, and placed shifted by the margin. The 4:3 picture
does not change by a pixel: perspective scenes show more on the sides, orthographic 2D stays centred. The game's
matrices, its tests and the 256×192 `g_native` (2D engine, display capture) are untouched.

**2D** (`gpu2d.cpp`): engine A's enlarged picture is built that much wider on frames that show 3D. The margin
pixels take the layers of the line's edge pixel (without a sprite on top): a background under the 3D carries on
sideways, a picture over the 3D (a fade, a full-screen menu) too; lines without 3D repeat their edge pixel. A
frame without 3D stays 4:3, drawn centred in the 16:9 area. HD text, effects and master brightness apply as usual.

**Touch** (`host.cpp`, `point_in_screen`, `touch_reach`, `host_touch`, `host_touch_wide`; game hooks in
`wide_touch.cpp`): the whole picture of the bottom screen is the touch screen, widened columns included, for the
mouse, the gamepad stylus (its cursor goes into them) and the scripts (`drive.py t -40 100`). The DS only gives
x from 0 to 255: the SDK's `TP_GetCalibratedPoint` (0x0200F1A0; IE1 0x0200F150) clamps the point (and the ARM7's
sample is an ADC reading, clamped too), so `host_touch` gives the ARM7 the nearest point of the 4:3 border. For
IE2 (FR and Glace), hooks of `config/ie2fr/hle.tsv` hand the wide x to the code that can take it:
- `Input_PollTouch` (0x0203F1DC) fills a ring of three TPData and copies the last good one to 0x020C44E0, which it
  hands to the touch listeners of the screens. That copy keeps the 4:3 point; while overlay 0 (the story: the
  field) is loaded and the bottom screen shows widened 3D, the hook keeps the wide x on the host (-96 to 351 at
  21:9). The game takes its point a frame late: a border point (0 or 255) right after the stylus was beyond that
  border gets the last wide x. The field menu's handler (`FieldMenu_OnTouch`, r1 = 0x020C44E0) gets the wide x, as
  a signed halfword, only for a touch that began on the bag icon (its hit test and its drag read it signed); for
  that call only, the 4:3 point coming back for the listeners after it. The same handler walks Mark towards the
  stylus and reads x as 8 bits there: given the wide x, a drag from the middle of the screen into the side columns
  turned him around (-4 read as 252, 262 as 6; fixed 2026-12-11). With the 4:3 border point, a touch in the side
  columns walks him towards that side, as on a DS. Matches (overlay 1) and the 2D menus keep the 4:3 point: their
  code was not checked for x outside 0-255.
- The bag icon (the menu, top right of the exploration screen, dragged anywhere; its place kept at 0x020D3B60 +
  0x938 and in the save at 0x5600): the drag (`FieldMenu_OnTouch`, `ov000` 0x02105DD8, at 0x02105F6C) clamps
  x - 16 to 1..224 (y to 1..160), keeps it in the icon's sprite (menu + 0xFA, x at + 0xA = menu + 0x104) and
  calls `Bag_SetPlace` (0x0209E2C8); `Bag_GetPlace` (0x0209E2D8) clamps it again when the screen opens (0 or less:
  224). In widescreen the icon goes up to x 254: the dropped icon's sprite is drawn up to 254 and hidden from 255
  (16:9 and 21:9; also gone at -39), the icon being dragged showing anywhere. That is the limit at the top right
  too (y reaches 1 there): the game draws no dropped icon further right, so the rest of the widened columns stay
  empty. The test that hides it was not found (not the OAM, a BOX_TEST or a clip-matrix read). The game's place
  never leaves the DS's range: `Bag_SetPlace` gets 224 for any wide x, which the engine keeps for the session, so
  the save is one a DS writes; `Bag_GetPlace` gives the wide x back when the screen opens in widescreen. A place
  past 224 in a save made with the first version of this hook (up to 249) is brought back to 224 when read, its x
  kept as the wide one. With widescreen off (turned off in the pause menu, or a savestate made in widescreen), the
  field menu's handler (called every frame) puts an icon past 224 back at 224 and has the game draw it again
  (`ov000` 0x02100B40, the sprite hidden then shown, as when a talk hides the menu); without that it stayed out of
  the 4:3 picture, where the stylus could not reach it. Widescreen on again, the wide x comes back when the screen
  opens.
- With widescreen off the hooks pass no x outside 0-255: the touch poll and the drag only act while the bottom
  picture has widened columns. A click or tap outside the drawn bottom screen (black bars, empty window area, the
  gap beside the small screen) is not a touch in any layout (`window_to_touch`; checked with xdotool in the
  hybrid, stacked, single, side-by-side, 16:9 and 21:9 layouts). A press inside the picture dragged out of it
  keeps its last point until it is lifted.
- `NTR_WIDE_LOG=1` logs each wide point and bag place (`[wide]`).

**Limits:**
- The game does not draw what it culls as off screen: objects (characters, props) beyond its own 4:3 view are
  missing from the sides, and parts of the scenery can stop short (a black corner in the 21:9 street). Looked at
  for widening (IE2, Ehime street and the Epsilon match, 21:9): the field sends about 8 `BOX_TEST` a frame, and
  answering them for the widened view (left and right planes moved out like the polygons') changed no pixel
  there or in the match, so the culling is not done with the geometry tests. The game reads `CLIPMTX_RESULT`
  through `G3X_GetClipMtx` (0x02002B54), about two matrices a frame, from NitroSystem's G3D code (0x0202A070,
  billboards), and the rest of its culling (map blocks, characters) is its own code on its own copy of the 4:3
  matrices. Widening that would mean finding and patching each of those tests per scene type (and IE1's), with
  the 2D markers and touch picking that use the same matrices; not done. Scaling the clip matrix the game reads
  back would move those markers, so it is not done either.
  Looked at again (2026-12-11): the field camera keeps its perspective at camera + 0x5DC * 0x12C (sin and cos of
  the field of view, aspect 0x1555 = 4/3, near, far; set by `ov015` 0x0213EDB8) and `ov015` 0x0213EDEC computes the
  projection from it into NitroSystem's G3D state (0x020BF340, camera matrix 0x020BF384). Giving that function a
  wider aspect makes the game send a squeezed 4:3 picture, so the renderer would have to stretch it back and the
  game's own screen positions (markers, touch picking) would be off: not done. The clip matrices the field reads
  back (about 20 a frame) are orthographic ones of its 3D sprites; widening their x on read and answering
  `BOX_TEST` for the widened view (`full_width` viewport) changed nothing in the Ehime street, so the late objects
  are not culled by those either. The test is still to be found in the game's own code.
- 2D drawn over the 3D near the screen edges (a dialogue box, a sprite) is cut at the 4:3 border or smeared
  sideways; the top screen's map (2D) stays 4:3.
- Only the 3D of engine A is widened; the screen showing a display capture of the other one stays 4:3.
- Matches: the field is widened, the HUD and the buttons (Début, Menu) stay 2D in the 4:3 middle, and the players
  outside the 4:3 view are not drawn (the same culling).
- Outside IE2's field (matches, menus, IE1, IE2's European cartridges), the game sees a touch beside the 4:3 part
  as one on its border (above). The bag icon goes only 30 columns into the right widened columns (above).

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
