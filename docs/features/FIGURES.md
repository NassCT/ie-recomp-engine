# Characters of the field in 3D (trial)

`NTR_FIGURES=1` (off without it, no setting yet): on the maps of IE1 and IE2, the players are drawn with their 3D models
instead of their 2D sprites. The models are those of the matches, read from the player's own cartridge; the game's
memory, collisions, scenes and saves are not touched.

Seen in the French IE1 and IE2 Firestorm on Linux: Mark alone and with the three who follow him, standing, running, turning,
behind the scenery, in the dark, under the menu, after a savestate, during a rewind, and in IE2 in the pictures in
between and in photo mode. **Not seen yet:** Blizzard, the
other languages, Windows, Android, a graphics card (the software renderer only), goal replays, story scenes.

## A second look, `NTR_FIGURES=2`

Nearer to Inazuma Eleven GO. On its maps GO draws 2D sprites too, as these games do: its 3D models are for the matches
and the films. What its sprites have, and the models of the matches had not on a map:

| | `=1`, the model as it is | `=2` |
|---|---|---|
| Head | as in a match | half larger, and raised towards the camera when the character faces it: about three heads tall |
| Line | none | thin and dark, around the character only |
| Light | by the direction of each face | soft, in two tones, from the upper left |
| Shadow | the sprite's own | round and soft, at the feet |
| Pictures | the cartridge's | four times finer and a little lighter |

The movements are the same in both: those of the matches. The values are at the top of `field_figures.cpp`.
Seen in the French Firestorm on Linux only: Mark, standing and running, and in one picture of the photo mode. IE1, the
followers and a graphics card: not seen with it. The line leaves a few dark dots under an arm, and its place is made for
the game's camera: seen from another side in photo mode it is a little thicker on one side.

## Who has one

`data_iz/model/char` has the head, the face and the clothes of 1729 of the 2064 characters of IE2: those who can play.
The passers-by, the shopkeepers, the adults and the animals have none: their sprite stays. To give them one, somebody
has to model them.

| File | Number |
|---|---|
| `psb`, the body | shape (`wearset.dat` +8) x 10000 + skeleton (`unitbase.dat` +0x54) x 100 + build (+0x46) |
| `ptb`, its cloth | `wearset.dat` +0 x 100 + `wearset.dat` +9; the clothes are the character's own (`unitbase.dat` +0x50) |
| `psh`, `psf`, the head and the face | head (`unitbase.dat` +0x44) x 100; the body's node `head` carries the face |
| `pss`, the boots | 1 + skeleton x 100: the same for all here |
| `pcm`, the movements | 6000000 + skeleton: frames 1 to 11, the run; 99999900 + skeleton: 1 to 9, the wait |

The skin is eight colours of `logic/palskin3d.dat` (`unitbase.dat` +0x47), in the place of those of its first line.

## How it works

- `runtime/src/figure3d.cpp` reads the files and poses the model. The cartridge has no walk for these skeletons: it is
  half way from the wait to the run.
- `runtime/src/field_figures.cpp` runs at each SWAP_BUFFERS. For each of the 24 places of CharacterManager
  ([`IE2-HOOKS.md`](../online/IE2-HOOKS.md)), it finds the sprite in the frame's list as the online players do, gives it a
  clear picture, and adds the model's triangles there, turned as the character is (its left hand at +x), with the sprite's tint. The run's
  beat comes from how far the character went. The sprite's shadow stays (`=1`).
- `gpu3d_add_host_triangle` puts them in the frame over the game's 2048 polygons: about 450 a character.

## What is missing to make it a feature

- A character's gestures in a scene (surprise, a bow, falling) are drawings of its sprite: here it only waits or runs.
- The shadow is the sprite's; the boots are the same for all; the clothes are the tracksuit of `unitbase.dat`, not the
  shirt the team wears.
- The movements' file (23 MB) is read whole; the first character seen on a map costs a moment.
- Nothing is drawn of it while playing online, which has its own hook.
