# A new map

Inazuma Eleven 2 (the four European languages, both versions). A mod can add places to the game: drawn in a 3D program
like any other model, with their own textures, walls, name, picture on the top screen, music, and ways in and out of the
maps of the game. The maps of the game stay as they are.

`tools/map.py` turns a folder with a model into a mod. Everything in the folder is yours, so you may share it too; the
mod holds nothing of the game but a patch that opens the way in. It needs Python 3.12 or later.

```sh
python3 tools/map.py new game.nds build/pitch --from mr12b05       # a small pitch to start from
#   ... change the model and map.json ...
python3 tools/map.py build game.nds build/pitch mods/pitch --author "Your name"
```

Turn `pitch` on in the launcher and walk to the way in. [`examples/secret-pitch`](examples/secret-pitch) is the map
`new` starts from. `build` again after each change; a second folder built into the same mod adds a second map to it.

## The model: `map.obj`

Any program that writes an OBJ with its materials does. In Blender: File › Export › Wavefront (.obj), with *Forward* -Z,
*Up* Y, *Triangulated Mesh*, and *Colors* if you painted the vertices.

- **Size.** A player is 2 high and walks 4.7 a second or so. `y` goes up, the camera looks from the south (`+z`) down to
  the north. The game's rooms are about 25 by 20. Nothing further than 500 from the middle.
- **Materials.** One image texture each, PNG, its sides 8, 16, 32... 1024. 16 colours are best, 256 the most; what is
  half see-through or more is a hole. When more than an eighth of a picture is partly see-through, such as a soft
  shadow or a window, it stays so, in 8 degrees and 32 colours. A texture repeats over a face as the UVs say.
- **Light.** There is none: paint it on the vertices (the colour multiplies the texture). Without colours, the sides are
  drawn a little darker than the tops.
- **Faces** are seen from the front only. Two faces at the same height flicker: leave 0.05 between them.
- **How much.** The console drew about 2000 triangles at once, and its maps have up to 1500. Textures: 100 KB or less.

Two kinds of objects are not drawn; they are recognised by the beginning of their name:

- `floor...`: what one walks on. It has to be there. Slopes and stairs are welcome, up to about 50 degrees. Two faces
  one walks between share their two corners: a corner in the middle of the other's edge is a wall.
- `wall...`: what stops the player, the front of the faces towards him. Without any, walls go up all around the floor:
  cut a hole in the floor where a tree or a bench stands and he goes around it.

## `map.json`

```json
{
  "map": "mr12b07",
  "title": "The secret pitch",
  "exits": [{"to": "mr12b05", "at": [0, 0, 14.5], "size": [3, 5, 1.5], "arrive": [10.4, 0, -3.5]}],
  "entrances": [{"from": "mr12b05", "at": [11, 0, -7], "size": [2, 5, 3], "arrive": [0, 0, 11]}]
}
```

| Field | What it is |
|---|---|
| `map` | Its number in the game: `mr`, the region (00 to 49), `b` outside or `i` inside, a number from 00 to 59 that no map of the game or of another mod has |
| `title` | The name on the top screen, 31 letters, of those of the game |
| `exits` | The ways out: a box on the ground (`at` is its middle, `size` its sides), the map it leads to and where one arrives there. `facing` turns the player, in radians |
| `entrances` | The ways in, the same way, from maps of the game |
| `others` | The maps of other mods that `exits` lead to |
| `music` | A music of the game (`M216`); as in the map one comes from without it |
| `sky` | What shows behind the model: red, green, blue, from 0 to 31 |
| `camera` | How much the camera looks down: -38, as almost everywhere |
| `model` | Another name than `map.obj` |

`python3 tools/map.py show game.nds mr12b05` prints how far one walks in a map of the game and where its ways out are:
pick a free spot for yours, one step away from where one arrives, or the player goes straight back.

The picture of the top screen is drawn from the model.

## Characters, chests, matches

Characters who talk and ask questions are written in the chapters' scripts, which know a map by its name: they can stand
on a new one ([`WORLD.md`](WORLD.md)). Chests, shops and training spots are not in `map.py` yet.

## Good to know

- **Do not save in a new map and then turn the mod off**: the save says the player is in a place that is not there any
  more. Leave it first.
- Two mods can add maps. They clash if they take the same number, or if both open a way in from the same map of the
  game (the maps of one mod may share it). Rarely (1 chance in 300), two other numbers want the same row of
  `mapidx.dat`. The game says so in its log and the Mods page shows it.
- Like every mod that changes the game, it is off online.

## How it works inside

A map is an entry in each of these packs, under a number worked out from its name (`mr12b07`: 1100 + 3600 × 12 + 7, + 700
inside = 44307).

| Pack | Entry | What |
|---|---|---|
| `model/obj/@/mr_nsbmd` | (36 × n + 22) × 100 + 1 | the model (`BMD0`): one node, a material and a shape a texture |
| `model/obj/@/mr_nsbtx` | n | its textures (`BTX0`) |
| `model/obj/@/mr_bcd` | 36 × n + 10 | the collisions, below |
| `script/@/mr_mbld` | n | the name, the ways out, the areas |
| `script/@/mr_mdjd` | n | which models are put where |
| `map2d/@/map2d` | n | the picture of the top screen: 16 colours, 32 x 32 tiles |
| `script/@/eve`, `evet` | 25040000 + e | what happens when one comes in: music, picture, name, camera |

`logic/mapidx.dat` gives e: 12 bytes a map, its name, then e as a u16.

**`BCD`.** A header of 0x20 bytes (`BCD\0`, u16 2, u16 2, u32 0x20, u32 number of meshes, 12 bytes, u32 scale), then the
meshes on multiples of 16: a box (6 × s32), u32 kind (2 what stops, 1 what one walks on), 12 bytes, u32 vertices, u32
triangles, u32 where each starts in the mesh. A vertex: 3 × s16, 1/4096 of the scale. A triangle: its 3 vertices, the
triangle beside each of its edges (-1: none), u32 0. `tools/ntr/nsbmd.py` writes 190 of the game's 195 plain ones back
byte for byte.

**The picture**, command `4037` of the script: 1, a label, the name, the x and y of the map's middle in the picture, the
pixels a step takes across and down, and a last number not understood (0 or 1). The console shows lines 32 to 223.
