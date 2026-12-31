# Teams shared between two saves (Contact Mode)

*Inazuma Eleven* 1 and 2 keep the teams received by wireless in the save, and play against them with one console:
title menu > Multijoueur > Contact Mode > Match. `tools/share_team.py` puts the team of one save in another one, as
two consoles would have done; no second console, no network.

```sh
python3 tools/share_team.py export friend.sav friend.ieteam    # the team of the story (--multi: "Equipe multi 1")
python3 tools/share_team.py add my.sav friend.ieteam new.sav   # in the first free place of ten
python3 tools/share_team.py list new.sav
python3 tools/share_team.py remove new.sav other.sav --place 1
```

It works on `.sav` files (Extras > Saves exports one and takes one back). The two saves are of the same game, in any
language. The team needs its 11 starters. To play, the game asks once for a team name and a crest (Contact Mode >
Paramètres > Nom et écusson) when the save has none.

## The block

After the game's data: at `0x7E04` in IE1 (`0x5210` bytes), at `0x7F4C` in IE2 (`0x53A0` bytes). Its CRC32 is at `0x8C`
and its size at `0x90`, both inside the summary, whose own CRC32 (`0x40`) is made again after. The game reads the
block only when its first word is 1 (`Replay_Load`: these functions, and the `replay` key of a `.iesave`, were named
when the block was thought to be the recording of a match). In memory: `*(0x020CB79C)` in the French IE2.

| Offset | What |
|---|---|
| 0x0000 | u32, 1 |
| 0x0004 | u16, matches won against received teams (sent with one's own team) |
| 0x0008 | ten teams of `0x834` bytes |
| 0x5210 | IE2 only: ten records of `0x28` bytes, the numbers of "Voir records" (+0x18 hours, +0x1A minutes) |

A free place starts with 0. A block left at `0xFF` is ten teams made of nothing: the game's screen stays black.

## A team

From the function that makes one's own before it is sent (ov003 `0x0211EB40` in the French IE2, `0x0211B7F4` in the
French IE1). "At" is where the tool takes it in the save, the same in both games.

| Offset | Type | What | At |
|---|---|---|---|
| 0x00 | u8 | 1: the place is taken | - |
| 0x01 | u8 | chapter | 0x50A |
| 0x02 | u8 | level: the mean of the eleven, rounded | - |
| 0x03 | i8 | place of the story | 0x4EC |
| 0x04 | u32 | play time, 1/60 s | 0x4DC |
| 0x08 | u32 | money | 0x4D4 |
| 0x0C | u16 | `profile.word_4e4` ? | 0x4E4 |
| 0x10 | u16 | its matches won | block + 4 |
| 0x12 | u16 | how many players ever joined | `players_joined` |
| 0x14 | 8 | the cartridge's wireless number | 0x548 |
| 0x1C | text, 24 | the player's name | 0x4C0 |
| 0x34 | text, 24 | who sent it ("Envoyé par"; a team can be passed on) | 0x4C0 |
| 0x4C | text, 128 | the message of presentation | 0x550 |
| 0xCC | u16, 2 | two items to win, among those the sender does not have; 11 and 21 when there are none | - |
| 0xD0 | u8 | bits 1-7: how many times it was sent (IE2) ? | - |
| 0xD4 | 16 x 0x70 | the players, as in the save, in the order of the lineup | `players` |
| 0x7D4 | 0x40 | the team, as in the save (`team_info`; +0x2D its crest, +0x3E the multiplayer formation) | `team` |
| 0x814 | u16, 16 | the lineup | `team` + 0x40 |

A multiplayer team is sent with its own formation in the place of the story's (+0x22 and +0x3E change places) and its
own numbers (+0x65 of a player copied to +0x57). Its lineup is at `team` + 0x80 in IE1 and + 0x90 in IE2.

## Checked

In the French games: IE2's own bytes for a team, taken from memory while it was sending, are the tool's, the two items
apart (drawn at random). In IE1 (a chapter 11 team in a chapter 6 save) and in IE2 (a chapter 11 team in a chapter 5
save) the team is listed, its players open, and the match starts. A save made by the game afterwards keeps the teams.
Not checked: a match played to its end, the other languages in the game.

The tool refuses a save or a team file whose checksum is wrong, texts without an end and a lineup that does not match
its players, and never keeps the two items a file asks for (always 11 and 21): a team file can come from anyone. It
also refuses a formation that is not one of eleven players (1 to 27 of `fmt.pkb`, for the story's and the multiplayer
one), a crest a player cannot choose (101 to 124), and a kit, an item or a technique past the end of its table. In
Inazuma Eleven 3, a formation or gloves of 0xFFFF stop the game and a formation of a match of four leaves the pitch
empty. These two games stand such a file better: ten bad ones were put in a save of each French game (2026-12-31), the list and the
team's page opened, then most of a first half played by the bot. Nothing stopped the game:

| In the team | Seen |
|---|---|
| formation 0 or 30 | nobody on the team's page; the match goes on, its players come to the duels |
| formation 200 | players out of the pitch on the team's page; the match goes on |
| formation 0xFFFF | a few players out of the pitch on the team's page; at the kick-off the bot waits for ever, by hand the ball moves (IE1: to an offside, not further) |
| crest 200 | no picture |
| kit, the team's items, the players' equipment at 0xFFFF; techniques at 600 or 0xFFFF | nothing seen (techniques: « ???? » without a kind) |

The refusal stays: a match to its end and the other languages were not tried. The launcher does the same (Saves › More › Friends' teams).
