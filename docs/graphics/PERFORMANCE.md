# Performance: 3D resolution, frame pacing and sound

Why a high 3D resolution (`[video] resolution_3d`, ×1 to ×10) made the whole game slow and the sound crackle, what
was measured, what changed, and what is left (roadmap 1.8.b, 1.7.c-17).

## The cause

- The 3D is drawn by the **software rasterizer** (`runtime/src/gpu3d.cpp`) at every resolution. The GPU (SDL_GPU,
  D3D11, OpenGL) only presents the finished picture and runs the optional AA/FSR passes. Nothing of the 3D moves
  to the GPU at ×4 or ×10.
- The rasterizer runs **on the game's thread**: `gpu3d_frame_start` (line 0 of each frame) calls `render_frame`,
  which splits the frame into bands over the `BandPool` (one band per hardware thread, the game's thread doing
  band 0) and waits for all of them. Then `gpu_vblank` builds the enlarged 2D+3D picture (`build_big_line`, also
  on the pool), and `host_present` uploads it (`SDL_UpdateTexture`) and presents it. The game does not run while
  this happens.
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

## What is left

- **Automatic 3D resolution** (proposed, not done; it would change a default, so it is the owner's call). The
  pacer already measures the work of the shown frames (`FramePacer::shown_work_ns`). An `Auto` choice, first in
  the list, could render at the highest scale whose measured work stays under about 70 % of a frame (lower one
  step after a second over budget, try one higher after 10 s well under it), with the chosen scale as the
  maximum. Light frames stay as the safety net for sudden heavy scenes. The default ×2 can stay: it costs about
  twice ×1 and stays under a frame on a modest 4-core PC; `Auto` could become the default once players confirm it.
- **Rendering off the game's thread**: the enlarged 3D frame only feeds the window, so it could be drawn on its
  own thread while the game runs the next frame (one frame of latency), with the native copy drawn at ×1 for the
  game. The workers are already busy with the bands, so this gains the game thread's share, not a multiple.
- **3D on the GPU** (`GRAPHICS.md`, phases after 0): the real fix for ×6 to ×10.
- **Sound when even light frames are too slow** (a full frame above about 4 frames' time): the game slows down
  and the sound runs dry. Time stretching (playing the sound slower without lowering its pitch) would make that
  a slow-down instead of cuts.
- **A measurement on real PCs** (1.8.b): `NTR_PACING_LOG=1` gives, per second, the frames, the pictures shown
  (`shown`), the frames caught up unseen (`caught up`) and the underruns.

## Measuring

Headless: load a savestate (`NTR_STATE_LOAD=2`, made with the same executable by `NTR_STATE_SAVE`), then
`NTR_HEADLESS=1 NTR_MUTE=1 NTR_EXIT_FRAME=<n> NTR_3D_SCALE=<s>`; the `[perf]` line at exit gives the average and
worst frame time; the process's CPU time comes from the shell (`/usr/bin/time`). With a window,
`SDL_VIDEODRIVER=offscreen SDL_AUDIO_DRIVER=dummy NTR_PACING_LOG=1` without `NTR_HEADLESS`. A profile:
`valgrind --tool=callgrind` on 20 frames with `NTR_3D_THREADS=1`.
