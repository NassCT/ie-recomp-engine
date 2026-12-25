# The hour and the weather

Evening, night, snow and rain, in the outdoor places and in the matches of IE1 and IE2. **Off at the start.** Pause › Display, or `config.ini`:

| `[video]` | Values |
|---|---|
| `sky_time` | `game` (as in the game), `clock` (the PC's: evening from 17:30, night from 20:00 to 6:00, dawn until 8:00), `evening`, `night` |
| `sky_weather` | `game`, `snow`, `rain` |

`NTR_SKY=night+snow` takes their place, for tests (`clock`, `evening`, `night`, `snow`, `rain`).

It needs `resolution_3d` 2 or more, and the processor then draws the 3D even when the graphics card was asked for (`backend_draws` in `gpu3d.cpp`). The game knows nothing of it: nothing is written in its memory, and what it can read back (the picture at native size, a display capture) is the DS's.

## What is seen

- **In a town**: a tint of the hour; at night the lit windows and lamps, their glow, and their light on the ground in front. The snow lies on what faces up, roofs included, thicker here and there; those who walk leave footprints, which new snow fills again in a minute and a half. The rain darkens the ground, makes puddles where the scene is reflected, and streaks.
- **In a match seen from above**: snow on the grass, with the lines in red as is done on a snowy pitch; footprints, and a trail behind the ball. In the rain, puddles and rings where the drops land.
- **In the duels and techniques**: the same as in a town, without the lamps; the sky gets darker at night.
- **Indoors**, in the labyrinths, in the menus: nothing.

## How

`sky.cpp` chooses once per frame from the place: `NTR_PRESENCE_AREA` tells a town from a match, the letter in the place's name an outdoor place (`mr01b04`: `b`) from a room (`i`). `sky.h` draws, once the scene is done and before what the game lays flat over it with the 3D engine (`over_scene`, `draw_sky` in `gpu3d.cpp`): the polygons of the panels are drawn last, after it.

The place of a pixel comes from its depth through the inverse of the projection, as for the soft shadows (SMOOTH-3D.md): the games put the camera in it. The way its surface faces comes from its neighbors. The units are those of the characters: some 14 high in a duel, a tenth of that in a town.

The match seen from above has no camera: it is flat tiles, all at one depth, behind quads for the characters. The corner of the first tile is the same in every picture up to a whole tile, and gives the scroll (`field_of`).

Footprints are a grid of 1024 x 1024 squares that starts over (`Tracks`). A character is found by its quad, or by its shadow in the match seen from above. They are not in the savestates: after a load or a rewind, the old ones stay until the snow fills them.

## Limits

- When a technique shakes the ground (« Pluie de météores »), the far end of the pitch can stay green for a fraction of a second.
- While fast forward is held, the pictures shown are drawn at ×2 with the effect (without it: at the DS's size), the others at the DS's size. A picture drawn again after a savestate or a rewind has none either, until the next frame.
- A savestate also keeps the enlarged picture of its moment, effect included: loaded with the effect off, it can be seen for a frame.
- The Japanese IE1 has it in the matches only: where it keeps the name of the place (`NTR_PLACE_MAP`) is not known.
- The preview of the Display page does not show it.
- Windows are found by their color (blue glass on what stands upright): a few blue signs light up too.
- The effects are drawn on the scene only. In a 2D screen of the game, there are none.
- On the graphics card: not done.

## Cost

A frame of the game, everything included, on a shared 4-thread server without a graphics card: only the ratios mean something.

| | without | night and snow | rain |
|---|---|---|---|
| town, ×2 | 6 ms | 13 ms | 14 ms |
| match from above, ×2 | 5 ms | 9 ms | 12 ms |
| duel, ×2 | 6 ms | 10 ms | 10 ms |
| town, ×4 | 13 ms | 29 ms | 42 ms |
| match from above, ×4 | 13 ms | 21 ms | 28 ms |
| duel, ×4 | 11 ms | 20 ms | 27 ms |

At 60 frames a second there are 16.7 ms: ×2 fits there, ×4 needs a faster PC (the Auto resolution goes down by itself). In the rain, the reflections take most of it.

Measured before the reflections and the light were shared between neighboring pixels. Since then, in town at ×4, painting the picture went from some 55 ms to 29 ms in the rain, and from 47 ms to 35 ms on a snowy night (time of that pass alone, on the same busy server).
