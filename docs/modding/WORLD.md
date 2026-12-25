# The places of IE1 and IE2: maps, exits, chests, characters, friendly match routes

`tools/ie_world.py` reads them from the player's own cartridge (`.pak` or `.nds`, every European one). It writes nothing
to the game. The JSON has the game's names: keep it to yourself.

```sh
python3 tools/ie_world.py export build/ie2fr.pak world.json       # everything below
python3 tools/ie_world.py path build/ie2fr.pak mr16b01 mr16b40    # the maps to cross from one to another
```

`tools/bot/world.py` uses the same maps to take the bot from place to place (`goto`, `visit`, `travel`, `talk`, `who`, `chest`, `match`,
`friendly`): the routes of the post-game were made with it.

"Checked" below means seen in the running game with the French cartridges. Files are named with IE2's folders; IE1 has
`data_iz/script/eve.pkb`, `data_iz/script/<map>obj.dat` and `data_iz/script/fr/<map>.mbld` as plain files.

## Scripts (`SSD\0`)

A header of 0x20 bytes (the length of the records at 0x10), the records, then the strings.

| Record | |
|---|---|
| u16 | index |
| u16 | size of the record |
| u16 | opcode |
| u8, u8 | number of arguments, ? |
| 4 bits each | type of each argument: 1 integer, 2 fixed point (1/4096), 3 string, 4 the result of a record, 5 a variable, 6 a variable to write |
| s32 each | the arguments, after the types (padded to 4 bytes) |

A string: u16 index of the record that uses it, u16 place of the argument, u16 size, u16 0, then the text.

Variables from 65536 on are the game's own, at 0x020DBEBC + 4 × (n - 65536) in RAM on the French IE2: 65541 is the
progress of the story (chapter × 10 000: 110 200 after the call of the coaches), 65542 the script of the chapter (checked).

Opcodes used here: `7003` =, `7005` <, `7006` ≤, `700e` or, `700f` and, `7001` set, `7002` not, `200c` run the event,
`305a` place a character (uid, layer, x, y, z).

## Maps: `mr_mbld.pkb` (IE1: `<map>.mbld`)

| Opcode | |
|---|---|
| `400a` | the map's name |
| `4027` | an exit: x, y, z, size x, y, z, ... the map it leads to (string), x, y, z of the arrival (arguments 11 to 13) |
| `4020` | an area: kind, x, y, z, size x, y, z |
| `4021` | what the area before it is: 4 a chest (its number in the map), 10 the way to the travel map, 16 a training spot, 6 a door (the map behind it is its string, x, y, z of the arrival are arguments 7 to 9) (checked for these) |

IE2's maps are numbered 1100 + 3600 × region + the number of the map (+ 700 for the inside ones): 8302 is `mr02b02`.

## Chests: `mrobj.pkb` (IE1: `<map>obj.dat`), `treasurebox.dat`

An object file: u32 count, 12 bytes, then 56 bytes an object. Byte 0 is the number in the map, byte 1 the kind (3: a
chest), the u32 at 0x28 the chest's number in `treasurebox.dat`. That file is a 16-byte header, then 16 bytes a chest,
numbered from 1: u16 item (`item.dat`), u16 count. Item 0 is an empty record. Checked by opening the chests of the
last cave of the forest (IE2) one by one.

IE1 (French cartridge, checked in the game): the chests already opened are bits from 0x020E0944 on, one a chest, the chest's
number in `treasurebox.dat` + 224 (221 is bit 445). Clear one and come back to the map: the chest is closed again.

## Friendly match routes: `PracticeGame0` to `4` (F: Firestorm, B: Blizzard; IE1: 0 and 1)

72 bytes a node (IE1: 92): u16 kind (low byte 1 a match, 2 the chest at the end of a branch, 0 the start), u16 number,
s16 x, y on the screen, s16 ?, s16 opponent (`team.pkb`), or the reward; at the end s16 match (record of `games.dat`),
four s16 links, u8 ?, u8 who may play (line of `ClearCondition.dat`: 1 wind, 2 wood, 3 fire, 4 earth, 5 girls, 6 boys,
7 level 35 or less, 8 level 50 or less, 9 nobody with a shoot technique, 10 with a keeper technique, 11 two consoles).

IE2: 0 the caravan, 1 Alpine's coach, 2 Mrs Hartland, 3 Mary Times' coach, 4 the secret warehouse. IE1: 0 Silvia, 1 Sonny
Raimon.

## What the event scripts say (IE1, read in `eve.pkb` and checked in the game)

The texts are in `data_iz/script/fr/evet.pkb` (LZ10): from byte 4, records of `u16` record index, `u16` argument,
`u16` size, `u16` 0, then the text. The arguments of the opcodes below are in the order of the script.

| Opcode | What |
|---|---|
| `0x3001` | a function or an event: number, then its type (`4119` when a map is set up, `4116` when one talks to somebody) |
| `0x6012` | the condition of the event it follows |
| `0x4027`, `0x7011` | the current map, a comparison of names |
| `0x4041`, `0x409D` | is this player in the team, how many of this item are in the bag |
| `0x4015`, `0x4020` | the character one speaks to, the answer to a yes or no question |
| `0x7010` | a random number between two bounds: many hidden players are there one visit in two |
| `0x4047` | runs another script: `(2, number)` |
| `0x4046` | the match that follows |
| `0x307E` | a screen: `(10, shop)` buys, `(16, shop)` sells |

A script chosen by map: `80000NN0` places the characters of the map, `81000NN0` holds what they say, `62000NN0` its
counter. `91CC0000` is the layer of chapter CC, `92xxxxxx` the story, `97xxxxxx` the special meetings.

The first argument of a map's area: 4 a chest, 6 a locked door (the last argument is the item that opens it), 8 a
counter, 10 the town map, 16 a training spot. IE1's spots 137 to 144 only give the team its strength back; 148 to 155
train one attribute.

Which team waits in a room of IE1's training centre: `data_iz/script/dgnmatch.dat`, 256 bytes a rank, 8 bytes a line
(weight, map event, match, 0). The Japanese cartridge has Professor Layton's team there (matches 259 and 260, weight 4 each);
the European ones have match 280 in both places, and the team is a placeholder (four times Steve Grim): it cannot be met.

IE1's player index gives its reward (item 137) when one leaves it with every listed Raimon player met: event 131.

Some of IE1's exits are 1 or 1.5 wide and far outside the map: nobody walks on them, a script uses them when one goes
through the real door. That door is where one arrives when coming back from the other map (`doors()` in `world.py`).

## Adding a character who talks

`tools/event_script.py` writes the character, his lines and a yes or no question into the chapters' scripts, from a
small JSON file, and makes the two files of a mod out of the player's own cartridge (`--help` has an example):

```sh
python3 tools/event_script.py add build/ie1.pak character.json my-mod
python3 tools/event_script.py show build/ie1.pak 91090000
```

What it has to respect, all seen in the game:

- A chapter's script has functions for both events, `4119` (the map is set up) and `4116` (one talks to somebody). Two
  new functions go at its end, with numbers no other has, under 256: a script being run keeps a byte for each.
- Byte 7 of a command is « wait until it is over ». The text of a question has 0 there: its answers show with it.
- A command has a word of argument kinds for every eight arguments, then the arguments.
- The index of the packs keeps the size of the largest entry (`0x1C`): the game takes that much memory to read one. IE2
  has free lines at the end, all ones.
- Some characters have no colours of their own outside their scene and show black (1752, the station's agent): 1754,
  is the policeman (variant 40 is the engine's own agent of the station: take another number).
