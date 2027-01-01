# Rounder models, cleaner textures, soft shadows

Three experiments for IE1 and IE2, **off**. The soft shadows are in Pause › Misc (Lighting), the two others are set by the environment. They only act when the 3D is drawn larger than on the DS (`resolution_3d` 2 or more):

| Variable | What it does | Code |
|---|---|---|
| `NTR_SMOOTH_MODELS=1` | the polygons of the models follow a curved surface: heads, balls and cones are round | `runtime/src/smooth_models.h`, `Rounded` in `gpu3d.cpp` |
| `NTR_CLEAN_TEXTURES=1` | the textures of the models and of the scenery are drawn again 4 times larger, without staircases or speckles | `runtime/src/clean_texture.h`, `clean_textures` in `gpu3d.cpp` |
| `[video] lighting = soft` or `full` (`NTR_SOFT_CORNERS=1` or `0` for tests) | soft shadows where surfaces come close to each other: under a chin, behind a ball, at the foot of a wall. | `runtime/src/scene_light.h`, `light_scene` in `gpu3d.cpp`; on the graphics card `runtime/shaders/gpu3d/corners.comp.hlsl`, `describe_corners` |

Only `1` turns them on. Nothing of the game is changed or stored: all is made while playing, from what the game sends to the 3D engine. What the game can read back (the picture at native size, the list of polygons) stays the DS's: when the game copies the picture (display capture) or a savestate is made, the frame is drawn once more as the DS does.

## Rounder models

Each triangle is cut into 4 or 16, whose new corners lie on a curved PN triangle (Vlachos et al. 2001). The DS gives no usable normals (the games mostly send colors), so they are found again: the corners are put back in space through the inverse of the projection, those at the same place are joined, and each gets the mean of the polygons around it.

- Two polygons that turn by more than 50° keep a sharp side between them (`kCrease`): a box, a goal post, a collar.
- A side is curved once for all the polygons that have it, so no gap opens.
- A side longer than 8 units stays straight (`kLongest`): in the matches of both games, those of the characters and of the ball are under 4 or so, those of the stadium above 8. Without it, a beam of the stadium became an arch. The drill of « Perceuse » has sides of 9.5 to 10 from its base to its tip: they stay straight, its rings are round.
- How finely depends on the size on the screen: a side that would bend by less than half a pixel stays straight (`kSeen`), one that bends by less than two is cut in two, the others in four (`kFine`). The players far away cost nothing. Two polygons cut differently share the places of their common side, so no gap opens there either.
- The depth stays that of the flat polygon, a little farther where the surface bulges. Without it, the ridge of the drill of « Perceuse », a mesh laid on a cone, sank into the cone. This does nothing in a frame whose depth is the distance (W-buffer, a bit of the game's `SWAP_BUFFERS`); the scenes seen so far use the other kind.
- Left as they are: shadows, polygons without perspective, polygons of more than four corners, textures the host draws.

The pictures made between two frames (`interpolate_3d`, `fps_cap = unlimited`) are rounded too. A technique of each game, eight pictures per DS frame at ×3 with all three options (863 pictures): the card and the processor give the same ones but for a color step on a few pixels, and fewer pixels blink from one picture to the next than without the options.

## Cleaner textures

1. The picture is enlarged along its lines (structure tensor), so that a slanted line stops being a staircase.
2. A Kuwahara filter takes the speckles of the 16-color pictures away.
3. What these steps took is given back, down to a step of 0.8 color levels: the light of an eye, the holes of a sole or of a net. No pixel gets a color that the game does not have around it, or a white line on the grass would have a dark band on each side.
4. The sides between two colors are made sharp again.

A glow or a smoke, whose transparency goes by degrees, is only enlarged: the other steps would make a plate of it, with steps around.

Two threads of their own make them: a texture is the game's until its clean picture is ready, a few frames later. One that the game changes all the time is cleaned once its part of the video memory has stayed the same for 4 frames, and at most 96 wait at a time. They are kept by content, so an animation that goes round is made once; above 96 MB, those not used for two seconds go. Polygons drawn like a 2D sprite, and textures with letters, are not touched. A mod's texture goes first.

## Soft shadows

Each point of the picture is put back in its place in the town or the stadium, from its depth and the inverse of the projection (the games put the camera in it). It then looks at 14 points around it, up to 3 units away (a player is some 14 high): what rises there takes light from it. This is worked out for squares of 2 x 2 pixels at x4, smoothed, and spread by depth so that a shadow does not cross the edge of a character. Opaque pixels only, before anything translucent is drawn; what is drawn flat like a 2D sprite gets none. Beyond 260 units there is none: the depth is too coarse.

On Android the contact-shadow grid is sampled at the DS's native resolution rather than twice native
resolution at ×2/×4. Both the processor renderer and the compute renderer use the same reduced grid:
about a quarter of the shadow cells, while the image itself stays at the selected resolution and the
depth-aware reconstruction still rejects shadows on flat UI/sprites. Very small contacts may be softer.
This does not change the game's own depth or its native readbacks. For reproducible comparisons,
`NTR_SOFT_CORNERS_PROFILE=performance` selects the same grid on any computer, and `quality` restores
the finer grid. Lighting remains off by default. The phone's actual thermal/performance behavior
still needs on-device verification.


On the graphics card, the frame is drawn in two times: the opaque triangles, four short passes (`corners.comp.hlsl`: places, shade, soften, apply), then what is seen through. One word more a pixel carries the state from one time to the other; none of this runs, and no memory is taken, when the option is off. A driver that refuses the shader only loses the shadows, and so does a picture too large for the extra word (×10 in ultrawide). The processor counts with doubles, which Metal has not: the shader counts the depth from the far plane instead, where floats are precise, and the two pictures are the same but for a color step on 0 to 14 pixels of a ×4 picture (273 pictures of a town, a match, duels and techniques of both games: 19 pixels at ×2, all three options on). That is why `NTR_GPU_COMPARE` leaves the shadows out on both sides, and why `gpu3d_compare --random N --soft-corners` allows one step.

Shadows thrown by a sun were tried too, and left out: the games already draw them under the characters, in the towns as in the techniques, and those of the buildings are in the textures. Ours only doubled them.

## Cost

With the first two, both renderers give the same picture, to the pixel (`gpu3d_compare`, NATIVE-3D.md); with the shadows, see above. Processor renderer, ×4, « Perceuse » in IE2, a shared 4-thread server, so only the ratios mean something:

| | per frame | processor time |
|---|---|---|
| as it is | 22 ms | 77 ms |
| rounder models | 32 ms | 101 ms |
| cleaner textures | 22 ms | 79 ms |
| soft shadows | 28 ms | 100 ms |
| all three | 47 ms | 156 ms |

A new texture takes about 2 ms (32 x 32), 8 ms (64 x 64), 38 ms (128 x 128) or 150 ms (256 x 256) of one of the two threads: the scenery of a new place becomes clean over a few tenths of a second. With the graphics card (`renderer = gpu`), what is left to the processor at ×4, on two town frames of IE1 and IE2: 1 to 2 ms as it is, 1 to 4 with the shadows, instead of 100 to 260. The rounder models are the only part that costs the processor something there: on a duel of IE2, 2 ms without them, 10 with (22 before the pieces followed the size on the screen). On a software graphics card, where only the ratio means something, the shadows make the drawing 1.6 to 1.9 times longer. Not measured on a real card.

## The DS's picture and back, while playing

With `NTR_TRIALS=1`, F10 shows the game as on the DS, and F10 again as in the settings (`as_on_ds` in `host.cpp`). The 3D goes to the DS's size, which leaves out all that only acts above it (the three options here, the weather, mods' large textures), the letters are the DS's, with no filter and no anti-aliasing. The widescreen stays, so that the two pictures have the same things at the same place: the one before fades over the new one in a third of a second (with a second window or one of our own pages, the change is at once). No setting changes, nothing is written, the game does not stop. Opening the pause menu goes back to the settings' picture. Off on phones and during a goal replay or the benchmark. `NTR_AS_ON_DS=900,1200` does it at those frames, for tests.

At the DS's size in widescreen, the last column on the right can show what is behind the picture, dark: so it was before, with `resolution_3d = 1`.

## Seeing it

```
NTR_SMOOTH_MODELS=1 NTR_CLEAN_TEXTURES=1 ./ie2
gpu3d_compare --processor --scale 4 --smooth-models --clean-textures --soft-corners --out <folder> *.frame
```

The frames have to be kept with `NTR_SMOOTH_MODELS=1` or `NTR_SOFT_CORNERS=1` (NATIVE-3D.md, `NTR_FRAME_DUMP`): it adds the polygons as the game sent them.

A video, before and after side by side, of a moment of a recorded session (`logs/replays/`), with its sound:

```
python3 tools/video_clip.py ./ie2 <session>.txt <session>.sav 6480-7080 clip.mp4 --screen bottom \
    --set NTR_SMOOTH_MODELS=1 NTR_CLEAN_TEXTURES=1 NTR_SOFT_CORNERS=1 --against
```

It plays the same buttons again (frame numbers as in the log), at any resolution, and works for any session without these options too. It needs ffmpeg.
