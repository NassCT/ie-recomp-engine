# Performance: 3D resolution, frame pacing and sound

Why a high 3D resolution (`[video] resolution_3d`, ×1 to ×10) made the whole game slow and the sound crackle, what
was measured, what changed, and what is left (roadmap 1.8.b, 1.7.c-17).

## The cause

- The 3D is drawn by the **software rasterizer** (`runtime/src/gpu3d.cpp`) at every resolution. The GPU (SDL_GPU,
  D3D11, OpenGL) only presents the finished picture and runs the optional edge smoothing. Nothing of the 3D moves
  to the GPU at ×4 or ×10.
- The rasterizer runs **on the game's thread**: `gpu3d_frame_start` (line 0 of each frame) calls `render_frame`,
  which builds triangles once (`TriSetup` with pre-filtered `y_top`/`y_bottom`), bins them into disjoint **16-row
  horizontal strips** (`kStripRows = 16`, L2-resident across clear and rasterization) at `scale >= 2`, and dispatches
  strips dynamically through an atomic counter on the reusable `BandPool` (`NTR_3D_THREADS`: `0`/unset = auto 1..4
  cores, `1` = single-threaded, explicit up to 16; active from 16 polygons upward, with zero-polygon frames skipping
  post-processing and pool dispatch; the game thread executes band 0 alongside workers) and waits for completion.
  Then `gpu_vblank` builds the enlarged 2D+3D picture (`build_big_line`, also parallelized on the pool), and
  `host_present` uploads it (`SDL_UpdateTexture`) and presents it. The game does not run while this happens.
- The work grows with the square of the scale: ×10 at 16:9 is 3400 × 1920 pixels (6.5 million, 100 times ×1),
  with five planes cleared and written per pixel (depth, flags, colour, alpha, sprite) plus the 32-bit picture.
- The game makes its sound one frame at a time (`sound_vblank` → `host_audio_push`, 547 samples). When frames
  take longer than 16.7 ms, the game makes less than a second of sound per second: the queue (67 ms) runs dry,
  the device plays gaps (`AudioPacer` refills them with silence and fades), and everything is slower. Neither
  pacer dropped pictures to keep the game at speed: unlocked (the DS clock) it never skipped a frame, locked to
  the display it skipped at most one in a row.

Callgrind, walking in Ehime, 3D ×6 in 16:9, one thread (`NTR_3D_THREADS=1`), 20 frames: 1.44 billion instructions
per frame, **81 % in `draw_fan_triangle`** (per-pixel rasterizing), 14 % in `build_big_line` (enlarged 2D
picture), 1 % in `post_process`; the game's own code and the sound are below 2 %.

## Four pixels at once (2026-12-24)

`rasterize_triangle_band` computes the edges, the depth, 1/w and the place in the texture of four pixels of a row together
(`struct Four`: SSE2 on x86-64, which has it always; a plain loop elsewhere), leaves out those that are outside or behind,
and does the rest pixel by pixel as before. Same operations in the same order, so the picture is the same to the bit:
`test_gpu3d_mt.py` draws with both, and six 1920 x 1080 windows of IE2 were compared with the version before. Pixels behind
are only left out at once where they do nothing: not in a shadow volume, a depth-equal polygon, on a shared edge, or
over an outline that keeps a second layer.

Milliseconds per frame, whole game, no window (IE1 chapter 11 and IE2 chapter 5, before and after). ×1 and ×4 on one core
(`NTR_3D_THREADS=1`) are processor time; ×4 on four threads is the time that passes, of which 16.7 ms is full speed:

| | IE1 ×1 | IE1 ×4, 1 core | IE1 ×4, 4 cores | IE2 ×1 | IE2 ×4, 1 core | IE2 ×4, 4 cores |
|---|---|---|---|---|---|---|
| Place | 8.9 → 4.5 | 88 → 27 | 32 → 12 | 8.2 → 4.1 | 91 → 26 | 29 → 11 |
| Menu open | 11.1 → 5.4 | 115 → 36 | 39 → 16 | 10.4 → 5.0 | 120 → 34 | 38 → 14 |
| Players page | 10.4 → 4.1 | 118 → 26 | 39 → 13 | 9.5 → 3.7 | 112 → 24 | 34 → 10 |

In a story match (6,100 frames of play with its duels and techniques, ×4, 4 cores, 2D included): IE1 24.4 → 8.7 ms, IE2 22.3 → 8.8 ms. 48
windows of 1920 x 1080 taken in those matches are the same before and after, but for what follows the clock (the small screen's
place and fade, the goal's message).

The 2D was then a third of the time at ×1: `TopTwo` works out the two highest layers of a whole line at once, and
`draw_text_bg` goes by tile rows and skips the empty ones. Per frame at ×1, one core: IE1 4.5 / 5.4 / 4.1 → 4.0 / 4.7 / 3.3 ms,
IE2 4.1 / 5.0 / 3.7 → 3.5 / 4.2 / 3.0 ms.

Without a window `resolution_3d` is not read: set `NTR_3D_SCALE`, or everything is measured at ×1.

## What a phone draws: native size, by the processor (2026-12-31)

Instructions of the match `match-ie1-ch11` up to frame 4200, native size, one thread, counted with callgrind on a PC (not
a phone, not a time):

| | billions |
|---|---|
| before | 176.5 |
| layers and color effects eight pixels at a time (`line_layers.h`) | 109.1 |
| tiles and whole textures decoded faster | 103.8 |
| decoded textures kept at native size too (`prepare_textures`, `plain`) | 94.2 |
| and the 2D that did not change (`NTR_NATIVE_2D=1`, on by default on Android) | 75.4 |

What is left first: the triangles (`rasterize_triangle_band`, 41 %). On Android they are shared between three cores at native
size too, from 64 polygons on (`NTR_3D_SHARE_SMALL=1` elsewhere): two matches of IE1 on a PC, tools included, 36.4 s
became 30.1 s, for 10 % more processor in all.

## The heavy pictures at native size, on a PC (2027-01-01)

A player at x1 reported short drops and a crackle "in the tower section, during the sunset, while the girl is talking": IE1,
chapter 1, `mr02b92`. At x1 a PC drew every 3D picture on one core; from x2 up they were already shared. The top of the tower is the
heaviest place of the beginning: a landscape, trees and beams in front of each other, whose triangles cover the picture five to six
times (two to three at the school). Such pictures are now shared between three cores at most at x1 too, when the triangles cover it
2.5 times or more and has 64 polygons or more (`kLargeSmall`, `triangles_cover`); the lighter ones stay on one core. Same pictures to the bit (150 compared).

IE1, top of the tower, time that passes per frame, tools included, no window, no graphics card, 4 cores at 2.1 GHz:

| | Average | 95 % of the frames under |
|---|---|---|
| kit 0.1.65 | 6.2 ms | 10.1 ms |
| before this | 4.3 ms | 7.5 ms |
| now | 2.5 ms | 3.9 ms |

## The 3D that did not change (NTR_KEEP_3D, 2027-01-01)

The games send their 3D again at every frame, the same one most of the time: 74 % of the pictures of a match of IE2, all of
them while someone stands still. At the DS's size, without a graphics card, `render_frame` compares what makes the picture
(the polygons, the registers 0x330 to 0x3BF and DISP3DCNT, whether a texture has other texels than before) with what made the
one on screen, and leaves that one when nothing differs. On by default; `NTR_KEEP_3D=0` draws every time, `NTR_KEEP_3D=2` is the
check: all is drawn, and what would have been kept is compared (`[3d] kept` in the log). Above the DS's size nothing is kept.

With it, `FourDrawn` (the lit, textured pixels, solid or seen through, four at once to the end, with the vectors of gcc and
clang; what is behind is left out pixel by pixel) and a table for the steps of the ADPCM sounds. Processor time a frame at x1,
one thread, phone settings, tools included, median of three, gcc on a 2.1 GHz PC; not measured on a phone:

| | Before | After |
|---|---|---|
| IE1, match | 1.80 ms | 1.53 ms |
| IE1, walking | 2.79 ms | 2.37 ms |
| IE2, match | 1.61 ms | 1.33 ms |
| IE2, walking | 3.13 ms | 2.77 ms |

clang, which makes the phones' code, gains more from `FourDrawn`: walking in IE2, 3.31 to 2.81 ms with it alone.

## The 2D that did not change (NTR_NATIVE_2D, 2026-12-31)

At native size, half of the processor's time goes to the 2D, which draws every line of both screens at every frame.
With `NTR_NATIVE_2D=1` (off by default, on by default on Android) a line made of the same things as in the last frame is left as it is:

- `kept_2d.h` knows what changed. Registers, palettes and sprite tables are compared. The video memory is taken out of
  the table of written pages: the first write to a page goes through `slow_write*`, which writes it down and puts it
  back. Before a line is drawn, the pages written since the last one are compared with what they held. It is
  exact whenever the game writes, also in the middle of a screen.
- `gpu2d.cpp` keeps, for each line, what it was drawn from. All the same: nothing is done. One layer changed: the
  others come from the last frame. Only the 3D changed: its picture is put in its place in the 2D, taken apart
  once (`Veil`).
- Never kept: the lines with letters drawn again in high resolution, the frames of a display capture, the screens
  shown straight from a video memory bank.

Milliseconds of processor per frame, one thread, IE1 (chapter 11), a walk and a match played by the bot:

| | walk | match |
|---|---|---|
| native size, all drawn | 3.77 | 2.36 |
| native size, kept | 2.65 | 1.67 |
| x4, all drawn | 22.2 | 9.4 |
| x4, kept | 21.1 | 8.3 |

The first 4,000 frames of IE2 (its opening, mostly 2D): 6.0 s of processor when all is drawn, 2.2 s when kept.

It takes about 4 MB. `NTR_NATIVE_2D=2` is the check: everything is drawn, and what would have been kept is compared with it
(`[2d]` in the log). `tools/tests/test_kept_2d.py` compares the two on made-up frames.

**With the graphics card's 3D** (`renderer = gpu`) the card already puts each screen together from the 2D layers. With
`NTR_NATIVE_2D=1`:

- only the lines drawn again are packed for it, and only what is new in them is sent (`Gpu3dLayers::changed`);
- a screen with neither new 2D nor new 3D is not put together again: its picture is still there;
- the processor no longer puts together its own picture of the lines that show the card's 3D, unless something reads it: the
  letters in high resolution, the marks of the controls (a gamepad or the keyboard in use), a display capture.

Milliseconds of processor per frame, IE1 (chapter 11), with a software Vulkan driver (lavapipe): most of what is left in
the match is that driver, doing the card's work. A real card was not measured.

| | walk | match | of which 2D, in the match |
|---|---|---|---|
| native size, all drawn | 2.4 | 4.4 | 1.9 |
| native size, kept | 0.9 | 3.2 | 0.4 |
| x4, all drawn | 2.6 | 28.6 | |
| x4, kept | 1.1 | 27.3 | |

With `hd_textures` (the 2D drawn again) none of this applies: every line is described again at every frame.

A 2D decoded by the card itself, from the video memory, would take at most the 0.4 ms that are left, and needs a shader for
every kind of background and sprite, while the captures, the marks and the letters still need the processor's lines. Not
done for now.

## Measurements

Machine: the development container, 4 virtual CPUs shared with other jobs (load average 10 to 18 during the
runs), so absolute times are high and noisy; the ratios between scales are what matter. `CPU` is the processor
time of all threads per frame (user + system), `wall` the time per frame. Headless (`NTR_HEADLESS`, no frame
limit), 16:9 (`[video] widescreen = 16:9`), 300 frames from a savestate: the Ehime street (walk) and the match
against Epsilon (kick-off). Method: "Measuring", at the end.

| 3D | walk: wall ms/frame | walk: CPU ms/frame | match: wall ms/frame | match: CPU ms/frame |
|---|---|---|---|---|
| ×1 | 19.0 | 9.4 | 7.4 | 5.2 |
| ×2 | 39.3 | 20.0 | 15.1 | 11.1 |
| ×4 | 142.5 | 78.7 | 48.3 | 32.4 |
| ×6 | 226.4 | 141.4 | 108.0 | 68.1 |
| ×8 | 377.8 | 230.2 | 173.2 | 116.8 |
| ×10 | 579.7 | 357.2 | 275.6 | 182.3 |
| ×10, light frame (after) | 11.3 | 7.9 | 9.3 | 5.4 |

From ×4, the CPU cost is about 1.8 times ×4 at ×6 and 4.5 to 5.6 times ×4 at ×10. That fits the report from a
PC that runs ×4 and ×5 well: ×6 starts to go over 16.7 ms, ×10 takes 3 to 5 frames' time, so the game ran at a
quarter to a half of its speed and the sound broke up. The last row is the same frame made light
(`NTR_LIGHT_FRAMES`, below): about the price of ×1 whatever the resolution.

With a window (SDL `offscreen` video driver, `dummy` audio device that plays in real time, `NTR_PACING_LOG`),
walking, 240 frames, before and after, run alternately. This machine cannot even keep ×1 at full speed (its
software Vulkan presents are slow and the CPUs are shared), so this shows the direction, not the numbers of a
gaming PC:

| 3D | game speed before (frames/s) | after | pictures/s before | after | underruns before | after |
|---|---|---|---|---|---|---|
| ×1 | 29.5 | 49.3 | 30.0 | 17.7 | 12 | 3 |
| ×2 | 19.4 | 35.3 | 19.8 | 13.5 | 31 | 7 |
| ×4 | 8.9 | 21.6 | 9.6 | 9.5 | 80 | 17 |
| ×6 | 2.9 | 7.0 | 3.9 | 4.7 | 119 | 49 |
| ×10 | 1.2 | 1.4 | 2.0 | 2.0 | 194 | 180 |

At ×10 here a full frame takes about 400 ms: more than 4 frames, so even with 3 light frames in a row the game
cannot keep up (see "What is left").

The pacer's simulation (`tools/tests/cpp/frame_pacer_test.cpp`) with shown frames of 20, 30 and 45 ms and light
frames of 5 ms: 59.8 (DS clock) or 60 (locked) frames/s in every case, with 42, 26 and 17 pictures/s; at 80 ms,
28 frames/s instead of 12.

## What changed

1. **Light frames** (`frame_pacer.h`, `host_light_frame`). The pacer measures the work of the frames it shows
   (without the present's wait for the display), averaged over about 16 frames. When that is above 90 % of a frame
   (overloaded) and the game is more than half a frame behind, the next frame runs without being shown, up to 3
   in a row (at least 15 pictures/s), locked to the display or not. Such a frame draws the 3D at native size
   (the game reads the same native picture at any size: `g_native` is sampled from the centre of each native
   pixel), builds no enlarged picture and is not uploaded or presented. The game and its sound keep their speed;
   only the picture loses frames. Isolated late frames are handled as before (locked: one frame caught up unseen;
   unlocked: made up by not waiting).
2. **No reallocation between sizes** (`fit_buffers`): the buffers of the other size are kept and swapped in, so
   alternating ×10 and ×1 frames (light frames, fast forward) no longer clears or allocates about 100 MB each
   time. They are freed when the 3D resolution is changed.
3. **The pause menu and screenshots** keep the last full picture (`remember_last` is skipped for light frames),
   and a frame where a screenshot is asked for is never light.
4. **Sound after a hiccup** (`AudioPacer::next`, `coming`): when the device ran out, the queue used to be refilled
   with silence up to the (grown) target before the next frame's sound: a 5 ms underrun became a 50 to 60 ms
   gap (a skip), and the frames being caught up right after then left the queue twice as long. Now the host
   tells the pacer how many frames the game is about to catch up (`FramePacer::frames_behind`, at most 4); only
   what they do not bring, up to half the smallest target, is filled with silence, and the rate correction
   (±0.5 %) brings the queue to the grown target over the next seconds. Gaps made on purpose (savestate, rewind,
   pause) are refilled as before. In the simulation, 50 and 60 ms hiccups every 20 s: 50 and 35 ms of silence
   queued before, none after, with the same number of underruns. This is the same code for IE1 and IE2.
5. `NTR_LIGHT_FRAMES=first-last` forces light frames (tests, measurements).

Checks: `tools/regress.py check` identical in the 12 cases (references recorded with the unchanged build; the
headless runs never make light frames); `test_ie2_light_frames.py` (a light frame's picture is native, the first
full frame after about 2000 light ones is the same picture, enlarged, as without them); new cases in
`frame_pacer_test.cpp` and `audio_pacer_test.cpp`. The sound the game makes itself (`NTR_WAV`, before the
host's queue) has no silent gap nor jump over 30 s of walking and 30 s of match: the skips heard at ×1 come from
the host's queue (late frames, the silence refill above), not from the mixer or the music streams.

## Automatic 3D resolution

`[video] resolution_3d = auto` (« Auto », first in the menu's list; the default on a PC since
2026-12-24: at ×1 the sharp font has no room for the letters the 3D engine draws; an option before) picks, while the game runs, the highest 3D resolution the processor keeps at full speed,
from ×1 to ×8. The pause menu shows the scale it chose in small (« Auto ×3 »), and the log says each change
(`[video] 3D resolution (auto): x2 -> x3 (a frame's work ... ms, ... ms of it at the 3D resolution ...)`).

- **What is measured** (`host.cpp`, `auto_resolution_frame`): for each frame shown in the window at full speed
  (not fast forward, rewind, a light frame or the background), its work without the present's wait for the
  display (as the pacer measures it), and the part of it spent drawing at the 3D resolution: `render_frame`
  and `render_tween` (`gpu3d.cpp`) and the enlarged pictures (`build_big_line` in `gpu_vblank`), added up by
  `gpu_add_scaled_work`. Only that part grows with the square of the scale.
- **How it decides** (`runtime/src/res_auto.h`, pure logic): averages over windows of half a second (at least 8
  frames) give W (the work) and S (its scaled part); the work at another scale n from the current one c is
  predicted as (W − S) + S × n² / c².
  - Down: three windows in a row above 90 % of a frame (1.5 s; a scene load or another short spike is left
    alone): the highest scale predicted under 70 % of a frame, at least one step lower, but not below ×2; when
    the work outside the 3D alone is above 60 % of a frame, one step only (a lower scale would not help);
    within 10 s of a step up (a trial that failed), back to the scale before. ×2 gives way to ×1 only after
    8 windows in a row over budget (4 s). The scale left is not tried again for 30 s, then 60 s, 120 s... up
    to 8 min.
  - Up, slow: the next scale predicted under 70 % of a frame during 10 windows (5 s) that drew 3D, at least
    10 s after the last change, and not blocked: one step up. A scale that already failed must be predicted
    under 60 % (its prediction was too low once).
  - The first 5 s after the start (the game loading, the first scene) are left out. (Owner's test of 0.1.32:
    a scene load took ×4 to ×1, and ×4, tried again from ×3 at a predicted 65 %, fell back 2 s later.)
  - Windows with little 3D (under a quarter of their frames: menus, 2D screens) do not count towards going up.
    The half second after a change or a restart of the pacing (pause menu, savestate) is left out, as are
    frames still shown at the old scale.
  - The steps are the menu's: ×1, ×2, ×3, ×4, ×6, ×8 (×10 is only chosen by hand). Auto starts at ×2 (or, when
    chosen in the pause menu, at the scale in use).
- **Light frames** stay the safety net between two decisions (a sudden heavy scene costs at most a second of
  light frames before the scale goes down).
- **Without a window** (`NTR_HEADLESS`, the tests, `regress.py`) nothing is measured: `auto` stays at ×2.
  `NTR_3D_SCALE` still overrides it.
- **Tests**: `tools/tests/cpp/res_auto_test.cpp` (`test_res_auto.py`) simulates processors whose frames cost
  rest + cost × scale²: a good PC (×4 at 56 % of a frame, ×6 at 104 %) climbs to ×4 in two steps (about 20 s)
  and stays there for ten minutes; a slow one (×2 at 96 %) drops to ×1 after 5 s + 4 s; the start and short scene loads change nothing, a longer load takes ×4 one step down; never below ×1 nor above ×8;
  a heavy scene (the 3D three times dearer for 20 s) steps down at once and back after, over budget 0.3 % of
  the time; a wrong prediction (a cost not reported) tries the higher scale ever more rarely: 11 changes in
  ten minutes; screens without 3D never raise it. `test_ie2_res_auto.py`: the game in a window (SDL's
  `offscreen` driver) with every frame slowed by `NTR_STALL` goes from ×2 to ×1 within a few seconds, and a
  settings file with `auto` is read without a warning.

## Warning when the PC does not keep up

The owner's decision of 2026-12-20: when the processor does not keep up with the 3D resolution chosen by hand
(a player's report: ×10 on a laptop, about 20 pictures/s, the sound cutting out a dozen times a second for 16
minutes), the game tells the player and offers a lower one; nothing changes without their answer. Auto changes it
alone, so it is left out.

- **When** (`runtime/src/perf_warning.h`, pure logic): once a second, a second is slow with 6 frames or more over a
  frame's time, or the sound running out twice or more, or the game under 90 % of its speed with most of the frames
  shown late (at ×10 a slow processor shows two or three frames a second: too few to count as many late ones, and
  until 2026-12-23 the player was never told). Told when 8 of the last 10 seconds were slow, at a scale
  above ×2, with at least 5 frames shown in them, and when the work drawn at the 3D resolution is at least a
  quarter of a frame's work (otherwise a lower scale would not help). Not judged: the first 20 s (loading), 2 s
  after the pacing starts over (pause menu, pause, savestate, change of scale), and the seconds with fast forward,
  rewinding, the benchmark, Auto or `NTR_3D_SCALE`.
- **The offer**: the highest of the menu's scales under the current one whose predicted work (as for Auto) fits
  70 % of a frame; at least one step down, never below ×2.
- **How**: a notice in the top right corner for 12 s, drawn like the achievement's with a yellow strip (after it,
  or under it, when one is on screen), then, when the pause menu opens within a minute, the question « 3D
  resolution too high » with « Switch to ×N » (stores `resolution_3d` in the version's `.ini`, as the Display page
  does) and « Keep ×M ». Escape, B / Circle, or closing the menu keep it. Once per session, whatever the answer.
- **Log**: `[perf] the PC is not keeping up with the 3D resolution x10 (… seconds with late frames or sound gaps;
  a frame's work …): the player is offered x4`, then `[perf] the player switched …` or `… kept …` (or `no answer
  to the offer …`). None of the words RecompLauncher reads as a fault.
- **Tests**: `tools/tests/cpp/perf_warning_test.cpp` (`test_perf_warning.py`) simulates sessions second by second;
  `NTR_SLOW_NOTICE=<frame>` shows the notice in the game (tests), and `test_ie2_perf_warning.py` checks the question
  in IE2's menu and the answer with the keyboard on Xvfb.

## Built-in performance benchmark

The built-in benchmark (`runtime/include/ntr/benchmark.h`, `runtime/src/benchmark.cpp`, roadmap 1.8.b) sweeps
3D resolutions live over a real gameplay scene and recommends the highest smooth `[video] resolution_3d`
setting for the host PC.

- **How to run**:
  - **Pause menu**: Display › Advanced, « Performance benchmark », as in Inazuma Eleven 3. The corner shows the progress; the menu opens
    again at the end with the scale it recommends, and a button that sets it. Not online.
  - **Command line / environment**: launch with `--benchmark` or `NTR_BENCHMARK=1` (works both windowed and
    headless). When launched via `--benchmark` or `NTR_BENCHMARK=1`, the process restores the original scale,
    writes the `[bench]` summary (and optional JSON), and exits cleanly on completion.
- **Configuration**:
  - `NTR_BENCHMARK_SCALES`: comma-separated scales to measure, clamped to `1..8` (default `1,2,3,4`; e.g. `1,2,3,4,6`).
  - `NTR_BENCHMARK_WARMUP`: warmup frames discarded per scale after switching resolution (default `30`, ~0.5 s).
  - `NTR_BENCHMARK_FRAMES`: measured frames per scale (default `900`, ~15 s per scale -> ~62 s total for 4 scales).
  - `NTR_BENCHMARK_OUT`: optional file path for a structured JSON report (parent traversal `..`, directories,
    control characters and symlink targets are rejected).
- **Metrics and recommendation thresholds**:
  - Target DS frame budget: `16.714 ms` (59.83 Hz).
  - Per scale, `BenchmarkScaleStats` records `mean_ms`, `p50_ms`, `p95_ms`, `p99_ms`, `max_ms`, `mean_3d_ms`,
    `observed_3d_frames`, and `over_budget_pct` (share of frames exceeding `16.714 ms`).
  - A scale is marked **sustainable** when `p95_ms <= 15.0 ms` (90 % budget), `mean_ms <= 13.37 ms`
    (80 % budget), and `over_budget_pct <= 5.0 %`.
  - `recommended_scale` picks the highest sustainable scale (minimum `1`). If a phase observed zero 3D frames
    (e.g. a 2D menu screen), its contribution stays capped at the conservative default `×2`.
  - Log output (`[bench]` lines) is strictly kept clear of troubleshoot trigger words (`missing`, `not found`,
    `error`, `failed`).
- **Tests**: `tools/tests/cpp/benchmark_test.cpp` (`tools/tests/test_benchmark.py`) covers fast/mid/slow PC
  profiles, zero-3D menu runs, warmup exclusion, percentile math, mid-run cancellation restoring original scale,
  JSON escaping and safe path checks, env/CLI parsing, and log-hygiene assertions.

## What is left

- **Rendering off the game's thread**: the enlarged 3D frame only feeds the window, so it could be drawn on its
  own thread while the game runs the next frame (one frame of latency), with the native copy drawn at ×1 for the
  game. The workers are already busy with the bands, so this gains the game thread's share, not a multiple.
- **3D on the GPU** ([`NATIVE-3D.md`](NATIVE-3D.md), `[video] renderer = gpu`, off by default): the real fix for ×6 to ×10.
- **Sound when even light frames are too slow** (a full frame above about 4 frames' time): the game slows down
  and the sound runs dry. Time stretching (playing the sound slower without lowering its pitch) would make that
  a slow-down instead of cuts.
- **A measurement on real PCs** (1.8.b): `NTR_PACING_LOG=1` gives, per second, the frames, the pictures shown
  (`shown`), the frames caught up unseen (`caught up`) and the underruns.

## The owner's Linux test (2026-12-11)

Fedora 45 KDE Wayland, i7-12800HX limited to 45/65 W (power profile Balanced) and thermally throttled
(`package_throttle_count` 241), RTX 3080 Ti Laptop, 1080p 60 Hz; kit 0.1.61 with the light frames; final settings
`resolution_3d = 4`, `interpolate_3d = true`, `post_aa = smaa`, Vulkan, `rewind = true`, vsync auto (locked to
60.002 Hz). 3 min 34 s from a new game, `NTR_PACING_LOG=1`: the game kept about 60 frames/s, but on average only 29
pictures/s were shown ("caught up" 27/s), with 109 underruns, getting worse over the session: 55-59 shown in the first
15 s, 47 then 33 from 15:32:04, 16-25 after 15:32:44.

What the log says:

- **It follows the settings and the scenes, not the time.** The steps line up with the visits to the pause menu
  (15:32:01, 15:32:43), and the session log shows settings changed there: `interpolate_3d` turned on at 15:33:04
  (the first `[3d] frames in between` line) and SMAA at 15:33:20 (`[host] post_aa: smaa`). The 3D resolution was
  not logged, so a change from ×2 to ×4 in the menu cannot be told apart from a drift; it is now logged
  (`[3d] resolution: xN`, `[3d] frames in between (interpolate_3d): on/off`). Late in the session (15:34:31) a
  lighter scene still showed 42 to 48 pictures/s: nothing of ours had grown.
- **Nothing in the engine grows with play time** at a fixed setting: the rewind buffer is bounded (`capacity`
  and 256 MiB of deltas, the oldest dropped in O(1)), its capture cost per frame is constant (and, since rewind
  states keep the 3D frame's polygon list instead of the enlarged frame, does not grow with the 3D resolution:
  IE1, school corridor, x10, 5.6 MB and 6.3 ms per capture, 30 s in 46 MiB, against 20 MB, 24.4 ms and only
  3.7 s in the 256 MiB before), the 3D buffers
  of both sizes are kept (no reallocation), the in-between logs keep their capacity. Measured here,
  headless, 3D ×4 with in-between frames and rewind (30 s) on, from boot through the opening and title screen:
  28 800 frames (8 min of game) in 4 min, each block of 1200 frames taking 8 to 13 s from the first to the last,
  with no trend (the container's load is noisy).
- **Shown pictures cost about 40-45 ms at the end** (18 shown + 42 light frames of a few ms per second): the
  pacer was at its floor (3 frames in 4 unseen, 15 pictures/s). With `interpolate_3d` the 3D work doubles: each
  real 3D frame (30/s) gets an in-between frame drawn at full size too. The throttled CPU at 45 W makes the
  same 3D slower than on mains power and a cool machine; that adds to it but does not explain the steps.

What changed:

1. **In-between frames give way under load** (`tween_paused`, `extra_frames_paused` in `frame_pacer.h`): when the
   shown frames take more than 90 % of a frame (the pacer's overload), no in-between frame is made until they
   are under 60 %; nor on a light frame or in fast forward (their 3D is native and an in-between frame was never
   shown there). Before, an in-between frame cost a full ×4 render and was often thrown away because the next
   frame was light. (Since then, on a display of 70 Hz or more there can be several, judged together: "Smooth 3D"
   in [`GRAPHICS.md`](GRAPHICS.md).) Pacer simulation: shown frames of 12 ms plus 12 ms of in-between frame, 36 pictures/s before,
   60 after (`frame_pacer_test.cpp`). The `[3d] frames in between` line counts the paused ones.
2. **No more trembling picture after light frames** (owner, Windows and Linux, from ×2): the game draws its 3D
   at 30 frames/s, so a frame that is shown without a new 3D frame shows the one drawn by the previous frame. When
   that one was light, it had been drawn at native size, and the picture blinked between coarse and sharp 3D every
   few frames. The light frame now keeps its polygon list, and a shown frame without new 3D draws it again
   enlarged (`redraw_light_front`); `test_ie2_light_frames.py` checks the two frames right after light ones.
3. The `[pacing]` line gives the shown frames' average work (`shown frame work`, ms): above 15 ms on a 60 Hz
   display, the 3D resolution (or the in-between frames, SMAA) is too much for the machine at that moment.

Judder (uneven picture intervals): the pacing log counts pictures per second, not their intervals, so it cannot
show it directly. With the pacer at its floor, pictures come 1 to 4 refreshes apart, which no pattern can make
smooth; the coarse/sharp blink above was the visible "trembling" and is fixed. Light frames are only made when
the shown frames are overloaded on average and the game is more than half a frame behind, so a small miss
alone never makes them (an isolated late frame is caught up as before). An even pattern while overloaded
(always the same 1 in N) is left as a possible next step if judder is still seen once in-between frames give way.

Advice for that PC: `resolution_3d = 2` (or `auto`, which picks it itself), `interpolate_3d` off, the power profile
Performance on mains power; then compare `shown frame work` in the `[pacing]` lines.

## Measuring

Headless: load a savestate (`NTR_STATE_LOAD=2`, made with the same executable by `NTR_STATE_SAVE`), then
`NTR_HEADLESS=1 NTR_MUTE=1 NTR_EXIT_FRAME=<n> NTR_3D_SCALE=<s>`; the `[perf]` line at exit gives the average and
worst frame time; the process's CPU time comes from the shell (`/usr/bin/time`). With a window,
`SDL_VIDEODRIVER=offscreen SDL_AUDIO_DRIVER=dummy NTR_PACING_LOG=1` without `NTR_HEADLESS`. A profile:
`valgrind --tool=callgrind` on 20 frames with `NTR_3D_THREADS=1`.
