# A new special technique, with its own scene

Inazuma Eleven 2 (the four European languages, both versions). A mod can add techniques to the game: their name, power,
cost and element, and a scene of their own, with the player's motion, the camera, the ball, the effects and the title.
The technique is one more; those of the game stay, and several mods can each add theirs.

`tools/technique.py` turns a technique of your cartridge into a folder anybody can edit, and the folder into a mod
that holds none of the game's files. It needs Python 3.12 or later, and Pillow if it has to draw the title.

```sh
python3 tools/technique.py list game.nds                        # the techniques, with their numbers
python3 tools/technique.py export game.nds 143 build/frost      # start from 143, « Tornade de feu »
#   ... edit the files of build/frost ...
python3 tools/technique.py build game.nds build/frost mods/frost --author "Your name"
```

Turn `frost` on in the launcher and it is in the game. `build` again after each change; the mod is written anew. A
second folder built into the same mod adds a second technique to it.

The folder is made of the game's files: keep it to yourself. The mod only has what you changed, as patches.

## The files of the folder

| File | What it is |
|---|---|
| `technique.json` | `name` and `description` (31 letters a name, 127 a description, `\n` for a new line), `type` (dribble, block, shoot, catch), `element` (wind, wood, fire, earth), `power`, `tp`. `row` is its number in the game and `animation` its scene's: other mods have to use other ones |
| `title.png` | The name shown over the scene, up to 160 x 32, see-through around the letters, 15 colours. Left as it was exported, it is drawn again from the new name |
| `motion/body0.json`, `body1`, `body2` | The player's motion, for the three builds of player: make the same change in the three |
| `camera.json` | `eye` is where the camera is, `lookat` the point it looks at, `roll` leans it |
| `ball.json` | The ball |
| `effect0.json`... | The motion of the effects |
| `effects/0/*.png`... | The textures of the effects. Same size; the colours of a picture are its palette (8, 16 or 32), and pictures that share one get it made again together when all of them change |
| `script.txt` | The scene step by step. Only the arguments change: which part plays when, how long it waits, the sounds |

A motion file:

- `parts`: the scene is cut in parts (`00_at_s0`, `01_at_s0`...), which `script.txt` starts one after the other. `start`
  and `end` are the frames it plays, `speed` how fast: 0.5 is slow motion. Change a part's speed in the motion, the
  camera, the ball and the effects alike, or they no longer go together.
- `bones`: for each, `move` (x, y, z, from its parent), `turn` (a rotation as w, x, y, z) and `scale`, one line a
  frame, or a single line when it does not change. The player's bones have names: `waist` carries the whole body, then
  `chest`, `head`, `arm1L` to `arm3L` (shoulder, elbow, hand), `leg1R` to `leg3R`...

Distances are the game's: a player is about 25 high, `y` goes up, the goal is towards `+z`.

## Giving it to a player

The technique exists as soon as the mod is on, but someone has to know it. In the same mod or in another:

- a player learns it: `unitstat.dat`, four techniques with the level of each ([`IE2-DATA.md`](IE2-DATA.md)). It counts
  for the players who join after the mod is on;
- a manual teaches it: `item.dat` 0x22 is the technique of a manual.

A save keeps the number of the techniques its players know. Without the mod, the number is an empty technique.

## Limits

- The number of frames and of bones of a motion stays that of the technique it starts from: pick one as long as what you
  want to do. The models of the effects stay too, with their textures changed.
- One scene for one player: start from a technique with partners for a scene with partners.
- Inazuma Eleven keeps each title in a file of its own, and a mod cannot add a file yet: not supported.

## How it is stored

What the tool writes is an ordinary [`data.json`](MODS.md#datajson-changes-that-add-up):

| Where | Key | What |
|---|---|---|
| `data_iz/logic/@/command.dat` | row | 28 bytes: the technique; 0x18 is its scene |
| `data_iz/logic/@/command.STR` | line | its name and its description |
| `data_iz/script/act` | scene | the scene's script (`.ssd`) |
| `data_iz/model/char/pcm` | scene x 100 + build | the player's motion |
| `data_iz/model/pac/cmr`, `bal_pac` | scene x 100 + n | the camera, the ball |
| `data_iz/effect3d/@/eff` | scene x 100 + n | the effects: a model with its textures, its motion, its colours |
| `data_iz/pic3d/script/@/mbv_c` | `mbv_c<row>.pac_` | the title |

The motions are the console's own NSBCA files, the effects NSBMD: `tools/ntr/nitro3d.py` reads and writes them.
