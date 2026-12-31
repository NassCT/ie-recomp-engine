# A place of the game, changed

Inazuma Eleven 1 and 2 (the four European languages, both versions of IE2). A mod can take a building away from a street of the game,
put another one there, open the ground it stood on, and add a shop with its seller. `tools/place.py` makes it from a
folder; for a place of your own, see [`MAPS.md`](MAPS.md).

```sh
python3 tools/place.py plan game.nds mr02b05 plan.png             # the place from above, squared, to read x and z
python3 tools/place.py build game.nds docs/modding/examples/new-shop mods/new-shop
```

[`examples/new-shop`](examples/new-shop) changes Mark's street: the house with the blue roof goes, a shop takes its
place, one walks in through the fence, the seller sells, and the picture of the top screen follows. The same
folder does for both games, whose street is nearly the same: one mod for each. Seen in the French IE1 and Firestorm.
A second place, the riverside (`mr02b04`), was changed the same way in Firestorm: 134 of the 136 outside maps of both
games go through the tool; `mr01b51` (IE1) has no textures of its own, `mr18b02` (IE2) moves.

The mod holds the models you drew, and patches over the player's own cartridge for the rest. A face of the game that
is cut is written again in the patch: share a mod that takes away a few buildings, not one that redraws a whole town.

## `place.json`

| Field | What it is |
|---|---|
| `map` | The place (`mr02b05`); `tools/ie_world.py` lists them |
| `remove` | What goes: `area`, the corners [x, z] of a piece of ground without any hollow, with what stands there higher than `above` (0.05) and up to `below`. Faces that cross the edge are cut; walls too. The ground is at 0, the shadows on it a little over |
| `add` | What comes: `model`, an OBJ drawn as in MAPS.md, `at` [x, y, z], `turn` in degrees. Its objects called `wall...` stop the player |
| `walls` | Lines [x, z] that stop the player, who is on their left as one goes along them |
| `shops` | `number`, one the game leaves free (36 to 63), `name`, `items` (numbers of `item.dat`, 32 at most). The prices are the items' own |
| `top_screen` | What to clear in the picture of the top screen, in its pixels (256 x 256): lists of corners [x, y]. Without it, the areas of `remove`, which may be a little off: the game's pictures are drawn by hand. `false` leaves the picture as it is |
| `characters` | As `tools/event_script.py` takes them. `{"shop": 36}` in `talk` opens the shop, with `"sell": true` to sell to it |

## Good to know

- The game keeps the characters of a place in the save: a new one shows once the player has left the place and come back.
- One place in a mod: a second one would write over the shops and the sellers of the first. Building it again starts
  its shops over.
- What stood somewhere may have ground missing under it: put yours, as `path.obj` does.
- A place has up to about 3000 triangles, and the console drew 2048 at once: what you add counts.
- Some places have other maps for moments of the story (`mr02b91`): each is changed on its own.
- Not yet: doors into the new building (make a map with MAPS.md and an area for its door), a ground of its own for a
  new model (`floor...`).

## For a building that does not look added

- About 16 pixels of picture for one unit, as the game's: 128 x 64 for a front of 8 by 4. Finer looks pasted, coarser blurred.
- No pure or flat colour: look at the houses next to it, and paint stains, darker edges, and the shade under what sticks out.
- Something dark on the ground: `shade.png` in the example, a soft picture partly see-through, on a face a little above
  the ground. Without it the building floats.
- A flat face is four corners, not two triangles.

## How it works inside

`tools/ntr/cut3d.py` reads the drawing lists of the map's models (`mr_nsbmd`), cuts the triangles along the sides of the
areas, and writes again only the runs that lost something. The new models are entries of `mr_nsbmd` after the map's
own, their textures go at the end of its `mr_nsbtx`, and `mr_mdjd` lists them: commands `4014` (how many models), `4016`
(one), `4017` (how many are put), `4019` (one put). The walls are the mesh of kind 2 of its `BCD`.

A counter of the game, and `{"shop": n}`, run `301e` (the dialogue goes), `4058 0`, `4089 style n` (0 food, 1 clothes, 2
boots), `307e 10 n` (buy; 16: sell), `3004 0` (IE1: 1).

The picture of the top screen is 32 x 32 cells of 16-colour tiles; command `4037` of the script played on arrival says
where it has the middle of the place and how many pixels a step takes. The ground and the new models are drawn over it
in its own 16 colours, one for each face.

IE1 has a file for each map where IE2 has packs: `script/fr/<map>.mbld` and `.mdjd`, `model/obj/fr/<map>a.bcd`,
`map2d/<map>_mn.pac_`; its scripts are in `script/eve`, those of the arrivals from 83000000.
