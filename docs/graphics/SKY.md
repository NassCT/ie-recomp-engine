# The hour and the weather

Evening, night, snow, rain, storm, fog and petals, in the outdoor places and in the matches of IE1 and IE2. **Off at the start.** Pause › Game, or `config.ini`:

| `[video]` | Values |
|---|---|
| `sky_time` | `game` (as in the game), `clock` (the PC's: evening from 17:30, night from 20:00 to 6:00, dawn until 8:00), `cycle` (the same day in 24 minutes: a second is a minute), `evening`, `night` |
| `sky_weather` | `game`, `changing`, `snow`, `rain`, `storm`, `fog`, `petals` |
| `sky_seasons` | `false`, `true`: with `changing`, only what the month has |
| `lighting` | `game`, `soft` (the soft shadows of SMOOTH-3D.md, indoors too), `full` (these and the sun, outdoors and in the matches) |
| `ground_marks` | `true`, `false`: what the techniques leave on the pitch (below) |

`NTR_SKY=night+snow` takes their place, for tests (the values above, `season`, `ground` and `sun`); `NTR_SKY_AT=1800000000` is the date, in seconds since 1970; it goes on with the frames.

**Under trial, in the menu only with `NTR_TRIALS=1`** (seen in both games, not validated by Nass): `sky_time = dawn`, `sky_weather = blizzard`, `leaves` or `clouds`; without it, a `config.ini` that has one plays as `game`. `NTR_SKY` takes them in every case. `NTR_TRIALS=1` also puts them among the weathers of `changing`.

It needs `resolution_3d` 2 or more, and the graphics card then draws the 3D when it can, even when `renderer = software` (`renderer_asked` in `host.cpp`; not on Android; `NTR_RENDERER=software` still wins). When it cannot, or does not keep up, the processor does it, much more slowly. The log has a `[sky]` line each time the hour, the weather, whether this place has them, the size or who draws the 3D changes. The game knows nothing of it: nothing is written in its memory, and what it can read back (the picture at native size, a display capture) is the DS's.

## What is seen

- **In a town**: a tint of the hour; at night the lit windows, their glow, and their light on the ground in front. The snow lies on what faces up, roofs included, thicker here and there; those who walk leave footprints, which new snow fills again in a minute and a half. The rain darkens the ground, makes puddles where the scene is reflected, and streaks.
- **In a match seen from above**: snow on the grass, with the lines in red as is done on a snowy pitch, or on the beaten earth, whose lines keep their color; footprints, and a trail behind the ball. In the rain, puddles with a sharp edge in a wet margin, darker at night, and rings where the drops land.
- **In the duels and techniques**: the same as in a town, without the lit windows; the sky gets darker at night. Some techniques leave the stadium for a place of their own (space, stripes that go by): the hour stays there, nothing falls, no mist (`Sky::in_stadium`: the game then sends nothing wider than some 60 units, against 660 and more with the stadium).
- **Storm**: the rain, leaning and thicker, a darker light, and a lightning every few seconds: a soft light over the scene that fades, never a white screen.
- **Fog**: thicker with the distance, in banks that drift; the lit windows color it at night.
- **Petals**: they fall slowly, and some lie on the ground.
- **Blizzard** (trial): the snow, its flakes drawn out by the wind, and veils of snow that go by. Half the veils in a match, for the techniques to be seen.
- **Leaves** (trial): of autumn, that turn as they fall, and in heaps on the ground.
- **Clouds** (trial): a gray light, and the shadows of the clouds that go over the ground by day.
- **Dawn** (trial): a pink and cool light. With `NTR_TRIALS=1`, it is also the one of the mornings of `clock` and `cycle`.
- **Changing** (`changing_weather` in `sky_look.h`): each ten minutes of the PC's clock have a weather: all of them once an hour, a clear sky included, in an order that changes. With `sky_seasons`: none two times in five, snow from December to February only, petals from March to May. The last ten seconds go over to the next one. Every weather goes over to any other in ten seconds, and so do the hour and the light, by themselves or chosen in the menu (`ease_look`): what falls stops first, in six, the ground dries or melts after it; in another place they are there at once. From rain to storm, each drop leans at its own moment.
- **The sun** (`sunlit`): what faces left and front is warm, what faces right is in the shade, the ground does not change. In the evening it is there without `lighting = full`.
- **Indoors**, in the labyrinths, in the menus: nothing.

**The weather that knows the scenery** (a trial inside the trial: `NTR_WEATHER_VOLUME=1`, in the towns only):

- **The mist lies on the ground** (`ground_mist.h`): a square of 64 by 64 steps of the place seen from above, where a fluid pushed by the wind goes around the walls, the cars and the trees; who walks pushes it aside. What stands there is read from the polygons of the frame. The picture then sums it along the view, so roofs and heads come out of it.
- **The drops splash**: 900 of them come straight down to the first thing the picture shows, a roof or the street: a ring, larger in a puddle, and three small drops.
- **The street lamps** (`sky_lamps.h`): their light on the ground, the walls, the people, the mist and the drops, and the air that shines around the glass. Their places were read in the models of the 162 outdoor places of both games: `mr02b02` and `mr02b07`, and in IE2 `mr10b01`, `mr13b03` and `mr18b02`. All five were looked at in the game.

On wet ground, a character has a reflection taken from the picture above the feet (`stood_over`), with or without the trial: the panels of the characters lean back as the view does, and a mirrored ray met them all at the height of the hair, a dark square. It is clearest in the puddles and fades away from the feet.

The other reflections (`seen_along`, rain with or without the trial) follow the mirrored ray in the picture. A point well behind what the picture shows is not a hit: without that, pieces of a sign or of an awning hung loose under the real one. A far reflection goes over to the colour of the clouds, and the ripples (`waves`) are a few slow sines: a fine noise cut the picture into bands. The edge of a puddle is soft.

## What the games already have

Looked for in both games with the weather off (IE2's maps and movies, the scripts' effects). `sky_places.h` has the list, and `fit_look` what becomes of ours there. **The game's own is never covered.**

| Place | In the game | Ours |
|---|---|---|
| IE2, the North Peak (`mr10b05`, `06`, `07`), until 30800 in the story | a blizzard: a picture of flakes laid over the view by the scripts, and the footprints of the story drawn on the ground | nothing at all; only our wind is heard |
| IE2, the peak near the school (`mr10b08`), until 30800 | the same, lighter | the same |
| IE2, Hokkaido's streets (`mr10b03`, `04`) | painted at night | the weathers, not the hour |
| the tower (`mr02b91`, `92`), IE1's school yard (`mr01b91`), IE2's Nara (`mr09b06`) | painted at dusk | the weathers, not the hour |

There, our snow and our fog take the light of the painted hour (`own_dusk`, `own_night`). With `changing` only, the rain of the north (`mr10`) is snow, and it never snows in Okinawa (`mr15`); a weather chosen by hand comes everywhere else. No rain, storm or footprints of the player were found in the games. The movies are left alone.

## The sound

`weather_sound.h`, made sample by sample from noise and sines: no recording, no file, nothing of a game.

- **Rain**: the hiss of the drops, the ground further away, and the drops that land close, one by one, some in a puddle.
- **Storm**: a heavier rain, wind in gusts, and thunder. The thunder follows its lightning by a quarter of a second to two and a half; the later, the weaker. One lightning in three has none.
- **Snow**: a soft wind; half as strong again in a **blizzard**, weaker with the **leaves**. **Fog, petals, clouds, the hours**: nothing.

It follows the weather that is shown (`hear` in `sky.cpp`): the ten seconds from one to the other, nothing indoors, in a film, or when the 3D is at the DS's size, where no weather is drawn. At a door it goes in 0.6 s, thunder included. It is added to the game's sound in `sound_vblank` (`arm7_sound.cpp`), so the volume, mute and `NTR_WAV` apply to it, and it is in no savestate. There is no setting for it alone.

The cartridges were searched for a rain, a wind or a thunder of their own: none was found (their sounds have numbers, not names), and the scripts of IE2's snowy places start none. With a weather chosen, the North Peak, where the game's own snow falls instead of ours, has our wind.

## The ground

With `ground_marks` (Pause › Game › Marks on the pitch), in the matches of the European IE1 and IE2:

- **Fire** burns the grass: flames, then embers and black grass. **Ice** freezes it. **A strong shot** (power 70 or more), and the blocks that shake the ground, tear the turf. The techniques of fire and ice do both. Shots, dribbles, blocks and saves count.
- It is seen in the scene of the technique, then on the field where the ball was, with a trail behind a shot as far as it goes in a straight line. Three seconds at full strength, then a trace that fades for half a minute of play: it waits while the match does. Eight marks at most, the oldest goes first.
- Snow melts or is swept under fire and strong shots. The rain and the night go over all of it, but the flames shine at night.

Only what is drawn changes: the match does not know.

`ground_marks.h` has the rules: which technique does what, by the number of its scene (`command.dat`, 0x18: the element a player reads in the menus says little about what is seen, « Tir glacial » is of wood), and the life of the marks. `sky.cpp` reads the match: the number of the scene being played (the events' manager, +0x1898 in IE1, +0x189C in IE2), the ball, the camera. `Sky::place_marks` puts the marks under the picture, by the sides of the field and not by the camera, which can be a frame ahead. `marked` in `sky.h` and in `sky.comp.hlsl` draws them.

A mod's own technique is not known unless its scene is in the lists (« Tornade de givre » is).

## How

`sky.cpp` chooses once per frame from the place: `NTR_PRESENCE_AREA` tells a town from a match, the letter in the place's name an outdoor place (`mr01b04`: `b`) from a room (`i`). `sky.h` draws, once the scene is done and before what the game lays flat over it with the 3D engine (`over_scene`, `draw_sky` in `gpu3d.cpp`): the polygons of the panels are drawn last, after it.

At a door, the games name the next place some twenty frames before the picture of this one is black (IE1; IE2 does it in the dark). The hour and the weather wait for the black (`sky_place.h`), a second at the most where there is no fade. After a quick save or a rewind they are at once those of the place loaded (`sky_state`), and the smoothed corners of the scene, which the effect needs, are in the savestate.

The place of a pixel comes from its depth through the inverse of the projection, as for the soft shadows (SMOOTH-3D.md): the games put the camera in it. The way its surface faces comes from its neighbors. On the graphics card, `sky.comp.hlsl` does the same in passes over the finished scene (`Sky::describe` gives it what it needs, `draw_sky` in `gpu3d_native.cpp` runs them): what falls is drawn flake by flake, the rest pixel by pixel. The two pictures are the same to the eye, not to the bit, so `NTR_GPU_COMPARE` and the 3D test leave the effect out. **A change to one goes in the other.**

A light of the game seen through, bright and blue (the ball on the ground that marks a spot, its beam), has no snow nor puddle on it and keeps most of its brightness at night (`glows` in `gpu3d.cpp`). Not in a match: the halo of a technique turned that blue for a picture or two, and the day showed through it. Nor is that halo a sprite there, even when it happens to be drawn straight (`halos_are_no_sprites`). A picture that is hardly there, seen through by more than three quarters, is not one: it is the foam of the tower lake of IE2, which would stay bright at night.

The units are those of the characters: some 14 high in a duel, a tenth of that in a town.

The match seen from above has no camera: it is flat tiles, all at one depth, behind quads for the characters. The corner of the first tile is the same in every picture up to a whole tile, and gives the scroll (`field_of`). Most pitches have small tiles, 30 at least in a picture; some have large ones, 16.

Footprints are a grid of 1024 x 1024 squares that starts over (`Tracks`). A character is found by its quad, or by its shadow in the match seen from above. They are not in the savestates: after a load or a rewind, the old ones stay until the snow fills them.

## Limits

- With `ground_marks`, the smoothed 3D keeps to the size the hour and the weather allow (8 million pixels) for the whole match, so that its look does not change when a technique comes.
- The marks on the pitch are not in the savestates: after a load or a rewind they are gone. The Japanese cartridges do not have them.
- When a technique shakes the ground (« Pluie de météores »), the far end of the pitch can stay green for a fraction of a second.
- While fast forward is held, the pictures shown are drawn at ×2 with the effect (without it: at the DS's size), the others at the DS's size. A picture drawn again after a savestate or a rewind has none either, until the next frame.
- A savestate also keeps the enlarged picture of its moment, effect included: loaded with the effect off, it can be seen for a frame.
- The Japanese IE1 has it in the matches only: where it keeps the name of the place (`NTR_PLACE_MAP`) is not known.
- The preview of the Display page does not show it.
- The windows that light up are a list of the games' own pictures, chosen by eye (`runtime/src/sky_windows.h`): a picture whose game data a mod changes, or one the list does not have, stays dark; one that a texture pack only replaces on screen still lights up where it is blue. The street lamps do not light up.
- The effects are drawn on the scene only. In a 2D screen of the game, there are none.
- At ×10 in a very wide window (only through the file), the graphics card has no room for it: no effect.

## Cost

**With the graphics card**, preparing a frame takes the processor 0.8 ms without the effect and 0.8 to 1.2 ms with it (town, ×4, 4-thread server). The card itself: a software one takes 1.5 to 1.7 times as long for the whole frame. No real card was measured yet. With the soft shadows and the rest (town, ×4, software card, whole frame): soft shadows 1.3 times as long, with the sun 1.7, a storm at night 2.5.
What the wet ground shows is looked up once for a pixel of the DS (pass 7 of `sky.comp.hlsl`; the processor's puddles are twice as fine, which here gains nothing at ×2 and takes 134 ms at ×4), and again for the pixels at the edge of something: for each pixel of the picture, in a duel, it cost more than all the rest together. Duel in the rain, 16:9, whole frame, software card: 73 → 47 ms at ×2, 231 → 97 ms at ×4; in a town, where the view from above leaves the picture at once, no difference.

**With the processor**:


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

The trial that knows the scenery, by the processor at x3 at night, in the street of the lamps (`mr02b07`, IE1): 91 ms of processor for a frame instead of 70 in the rain, 83 instead of 65 in the mist, all threads together, on a slow machine of 4 cores. Not measured on a real graphics card.

Later, in the same street in the rain with the trial: of the processor time that painting takes, about half is for the wet ground, and half of that for following what is mirrored. Working out the way of a mirrored ray once took a tenth off the painting. Where the scenery trial is on or off now changes the whole frame by less than a tenth.

**A modest machine** (1 January 2027, two cores of the same server, ×2, no graphics card; real time of a frame of the game with everything in it, 16.7 ms being full speed):

| | IE1, `mr03b01` | IE2, `mr10b03` (Hokkaido) |
|---|---|---|
| without | 13.8 ms | 14.4 ms |
| night | 17.7 (20.6 before) | painted at night by the game: 14.4 |
| clouds | 16.5 (18.9 before) | |
| rain, night and rain | 22, 23.5 (24.6 before) | 23.5, 23.7 |
| night and snow, night and fog | 23, 25 (before) | 19.5, 20.0 |
| night and rain, lighter by 2 | 19.5 | |

Half of what was gained is for every option that changes the 3D: a rewind state no longer draws the frame again at the DS's size. The rest: the light of the windows is spread by two cores, and the way the surfaces face is only looked for when something needs it.

**Lighter by itself** (`runtime/src/sky_effort.h`): when the processor paints and the work of a frame stays above 88 % of it for a second, a first step: 40 % fewer drops, flakes and petals, and the mist, the reflections and the shapes worked out for a whole pixel of the DS. Then a second one: the wet ground between the puddles shows the clouds only; the puddles keep their reflections. Each step takes two seconds, drop by drop and band by band. It goes back ten seconds after the work falls under 68 %, and waits twice as long when that fails. With the automatic 3D resolution it comes before ×1, where there is no weather. The log says it: `[sky] weather lighter by 1 of 2`. With a graphics card nothing of this happens, nor in a photo.

