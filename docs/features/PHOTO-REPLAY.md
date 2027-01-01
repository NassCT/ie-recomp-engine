# Photo mode and goal replays

**Off since 2026-12-24 in the three games** (owner): no page in the menu, no shortcut, no notice after a goal, and nothing is
recorded for a replay. The code stays; `NTR_PHOTO_REPLAY=1` switches it on for tests. What follows describes it when on.

Two Solo features of the DS engine (IE1 and IE2), added on 2026-12-22. Neither changes the game:
photo mode draws a copy of the last 3D frame again, and a goal replay always ends by loading back
the exact state it started from. Both are off online (fair play): their shortcuts do nothing and the
Photo page of the pause menu is not listed.

## For players

**Photo mode** — `F10` (rebindable in Controls, `photo_mode`), or Pause › Photo › *Open photo mode*.
The game stops on the frame on screen and the 3D scene can be seen from anywhere:

| Action | Mouse | Keyboard | Gamepad |
|---|---|---|---|
| Turn around the scene | drag (left button) | W A S D | left stick |
| Pan | drag (right or middle button) | arrows | right stick |
| Move forward / back | wheel | R / F | right / left trigger |
| Zoom (field of view) | Shift + wheel | Page Up / Page Down | RB / LB |
| Tilt (roll) | panel | Q / E | pad left / right |
| Save the photo | panel | Enter or F12 | A |
| Reset the camera | panel | Backspace | Y |
| Hide the panel | — | H | X |
| Touch screen under the photo | panel | B | Back |
| Tone (none, black and white, sepia, warm, cold) | panel | T (next) | — |
| Back to the game | panel | Esc or the photo key | B |

The panel also has contrast, saturation, brightness and vignette, the photo's size and the
switch for the 2D elements the game draws in 3D (flat projections: menus, marks; hidden by
default). Photos are PNGs of 1 to 4 times the 3D resolution of the Display page (`[photo] size`,
x16 at most), written to the screenshots folder as `<version>-photo-<date>-<time>.png`, so the
launcher's gallery shows them.

**Goal replay** — after a goal in a match, a notice offers it for 5 seconds (`G`, rebindable,
`goal_replay`); it is also on Pause › Photo › *Watch the last goal again* as long as the goal is
still in the rewind memory. The replay starts `[photo] replay_seconds` (6, 10 or 15) before the goal
and ends 2.5 s after it (or now, if sooner), at `[photo] replay_speed` (100, 50 or 25 %; slow motion
is silent). During it: Space pauses, Up / Down or + / - change the speed, C switches the free
camera (the photo mode's controls), the photo key opens photo mode on the replayed frame, Esc / B /
the replay key go back to the match at once. The match then goes on exactly where it was.
It needs rewind (Game page, on by default).

Settings (`.ini`, section `[photo]`): `size = 4`, `replay_offer = true`, `replay_seconds = 10`,
`replay_speed = 50`.

## How it works

### Photo mode (`runtime/src/gpu3d.cpp`, `runtime/src/photo_camera.h`, `host.cpp run_photo`)

- While armed (`gpu3d_photo_arm`), `emit_polygon_as` also keeps each polygon **before culling and
  clipping**: its clip-space vertices (20.12), attributes, texture, palette, viewport, and the
  index of its projection matrix (each distinct `gx.proj` of the frame is kept once). At
  `SWAP_BUFFERS` that list becomes the kept frame (`gpu3d_photo_generation` counts them). Not
  armed, nothing is recorded (no cost). In-between frames (`interpolate_3d`) are not recorded.
- The free camera works in the **game camera's eye space**, read from the projection matrix even
  when the game folds its camera into it (IE2's towns: projection = camera × frustum, rigid):
  column 3 gives minus the depth (`w`), columns 0 and 1 the focal scales `a`, `b` (their length
  over column 3's), column 2 the depth mapping `z = c·depth + d` (`photo_frustum`). Eye space is
  `(x / a, y / b, -w)`; the free camera orbits a pivot on the view axis at the median depth of the
  frame's vertices, pans, dollies and rolls there, then the frustum (focal scales times the zoom)
  gives the new clip space. All of it is one 4×4 matrix per projection (`photo_clip_matrix`),
  identity for the game's own view.
- Polygons with a flat projection (column 3 = 0: menus and marks drawn in 3D) are left out, or
  drawn unchanged when the panel's switch is on.
- `gpu3d_photo_render` culls, clips and projects the moved polygons with the same code as the game
  (`clip_and_project`, shared with `emit_polygon_as`), sorts them like the hardware, and renders
  them with `render_frame` at the asked scale (`g_scale_forced`, 1 to 16). The render planes in use
  (front/back frames, depth, flags, coverage, spares) are set aside and put back, so the game's
  frame and buffers are untouched (checked by `photo_test.cpp`).
- The hour and the weather (`docs/graphics/SKY.md`) are in the photo too: the moved corners and the moved projections are handed to
  `sky.h` as those of a frame, so the rain, the snow and the lamps keep their place in the town whatever the camera.
- The look (`photo_apply_look`) is applied to the finished ARGB picture.

### Goal replays (`host.cpp`, `runtime/src/savestate.cpp`)

- Each rewind state is tagged with the **game frame** it was taken at (`rewind_tag_next`,
  `rewind_tags`): the host counts the game's frames apart from replayed ones, and goes back with a
  rewind (`rewind_newest_tag() + 1`). The host also logs the input of each game frame (keys, pen,
  touch point), two minutes of them, from `record_frame_input`.
- A goal is the score the game **shows** (`NTR_MATCH_GOALS`, read by `match_goals_now` in
  `discord.cpp`) adding up to one more during a match (IE1 and IE2, every cartridge with those
  addresses). The game decides it as the shot leaves (`NTR_MATCH_GOALS_REAL`), 4 to 11 seconds
  earlier: that moment is kept for the replay only. Until 2026-12-24 the notice came then, and told
  the end of the shot.
- `replay_start` picks the first rewind state at or after `replay_seconds` before the goal, or two
  seconds before the shot when its film is longer than that (and inside the input log).
  The replay ends 2.5 seconds after the goal is shown. `goal_replay_request_begin` then, on the main fiber: rebuilds **copies**
  of the states from there (the rewind memory is not touched), keeps one every 60 frames as
  checkpoints, serializes the current state (to come back to), and loads the first one.
- While replaying, `held_buttons`, `pen_down`, `host_touch` and `host_touch_wide` give the game the
  logged inputs; rewind captures, achievements and the Discord presence are paused; scripted inputs
  and the player's keys do not reach the game. At each checkpoint the kept state is loaded again
  (`goal_replay_request_sync`); if main memory differed, the replay had drifted
  (`[replay] ... N checkpoint(s) out of step` at the end; 0 in the tests: the game runs the same
  way twice). At the end (or Esc), `goal_replay_request_end` loads back the state from before.
- Slow motion repeats the shown picture (`replay_after_present`), then restarts pacing; the free
  camera re-renders each replayed frame through `gpu3d_photo_render`.

### Logs

- `[photo] open at frame F (N polygons)`, `[photo] WxH saved to PATH`, `[photo] no 3D picture at frame F`.
- `[replay] goal shown at game frame F, shot at S (a - b)`, `[replay] goal replay from game frame S to E (goal at G)`,
  `[replay] from game frame S (K checkpoints), memory H`, `[replay] back: memory H (same); N checkpoint(s) out of step`,
  `[replay] back to the match at frame F`. None of them uses a word RecompLauncher reads as a failure.

### Test hooks (environment)

| Variable | Effect |
|---|---|
| `NTR_PHOTO_FRAME=F`, `NTR_PHOTO_OUT=path.png` | at frame F, take a photo without a window (headless too) |
| `NTR_PHOTO_YAW=deg` | that photo turned by `deg` degrees |
| `NTR_PHOTO_VIEW=yaw,pitch,roll,dolly,zoom,contrast,vignette,tone` | the whole view of that photo |
| `NTR_LOG_PHOTO=1` | log each kept projection matrix (perspective or flat) and its polygons |
| `NTR_REPLAY_GOAL=F` | a goal at frame F (outside a match too) |
| `NTR_REPLAY_AT=F` | start the last goal's replay at frame F; also turns rewind on headless |

### Checked in a real match

IE2, the Epsilon match (11 against 11, `story3-epsilon-match.sav`, the route of
`tools/regress_cases.json`'s `match-kickoff` played by the match bot): a real goal by Epsilon was
seen (at game frame 8804, 5 - 1); its replay from 10 s before (the bot's inputs of
then) showed the shot again, ran with 0 checkpoints out of step, and main memory was the same after
it. A photo of the technique cut-in at 4× the 3D resolution, from another point of view, was taken
in the same match.

### Tests

`tools/tests/test_photo_replay.py`: the C++ unit test `tools/tests/cpp/photo_test.cpp` (camera math,
folded camera, filters, photo render at 4×, game frame untouched), the shortcuts and settings, and,
with IE2 and the bot's save `build/checkpoints/story3-ehime-arrivee.sav`: a 2048 × 1536 PNG (4 × the
×2 3D resolution) from two points of view, and a replay whose frames are the same pictures as the
first time, with main memory identical after it and the game then going on to the pixel as in a
run without the replay.

## Limits and next steps

- Photo mode needs a frame of 3D polygons: a 2D-only screen gets « no 3D scene on screen ».
- Sprites drawn as 3D quads (characters) turn with the scene; from the side they look flat.
- Off-centre frustums are read as centred ones (not met in IE1/IE2).
- Lighting and fog are those of the game's view (lighting is per vertex, done by the game).
- A savestate loaded then saved again is not byte for byte the same (a part after the thread
  section differs; seen with a plain load too, not from the replay); main memory is.
- IE3 (3DS engine): to do the same way there (the 3DS GPU path differs).
