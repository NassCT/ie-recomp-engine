# IE2's data: players, special techniques, teams

What is known of the tables of *Inazuma Eleven 2* (French cartridges, `BEEF` Tempête de Feu and `BEBF` Tempête de Glace, which share them) that hold the players and the
special techniques, and the teams (feuille de route 4.1.b and 4.1.c). Found by reading the tables of the player's own game next to
what the game shows (names, positions, elements) and by changing them in a mod; nothing of the game is in this
repository. All numbers are little-endian. "?" marks what is not understood yet: `tools/ie2_data.py` keeps those bytes
as the game has them.

```sh
python3 tools/ie2_data.py export build/ie2fr.pak data.json           # players and techniques as JSON
python3 tools/ie2_data.py apply build/ie2fr.pak data.json mods/MyMod  # a mod with the changes, as .bps patches
```

Change only what you want in the JSON (or keep only those entries: a player is `{"id": 1, "kick": [20, 90, 1]}`);
`apply` writes the fields that differ from the game. Checked in the game: a player's name changed this way shows in
the dialogues (the speaker's tag). The JSON comes from your game: share the mod, not the JSON.

## Players: `data_iz/logic/fr/unitbase.dat`

2 400 records of 96 bytes; the record number is the player's id everywhere else (teams, saves, techniques).

| Offset | Size | Field |
|---|---|---|
| 0x00 | 32 | Full name ("Mark Evans"), the game's letters (ASCII, one-byte letters of `config/ie2fr/charset.tsv`, Shift-JIS) |
| 0x20 | 32 | Short name ("Mark"): the speaker's tag in dialogues, the match screens |
| 0x40 | 1 | Experience curve (1 to 6): the curve of `data_iz/logic/lvup_exp.dat` that turns the experience into the level ([`IE2-SAVE.md`](IE2-SAVE.md); checked on every player of a playthrough's saves) |
| 0x41 | 1 | Team, in the order of the story (1 Raimon, 2 Royal Academy...) |
| 0x42 | 2 | ? (usually the id) |
| 0x44 | 2 | ? (usually the id) |
| 0x46 | 2 | ? |
| 0x48 | 2 | ? (the id, or another player's: a shared look?) |
| 0x4A | 2 | ? (usually the id) |
| 0x4C | 4 | ? |
| 0x50 | 2 | ? (0x193 for most; other values for the girls and a few players: a set of animations or voices?) |
| 0x52 | 1 | Sex: 1 male, 2 female |
| 0x53 | 1 | ? (0x0D to 0x0F, 0x23: the size of the body?) |
| 0x54 | 1 | ? (0 to 2) |
| 0x55 | 1 | Position in the high 4 bits: 2 goalkeeper, 4 defender, 6 midfielder, 8 forward (0: not a player) |
| 0x5A | 1 | Element: 1 wind, 2 wood, 3 fire, 4 earth |
| 0x5E | 2 | Number in the player list |

`unitbase.STR` holds the profiles (strings of 32-byte steps, as the other `.STR`).

## Player stats: `data_iz/logic/fr/unitstat.dat`

80 bytes a player, same order as `unitbase.dat`.

| Offset | Size | Field |
|---|---|---|
| 0x00 | 2 × 3 | FP: at level 1, at level 99, growth curve (1 to 5) |
| 0x08 | 2 × 3 | TP: the same |
| 0x10 | 4 × 7 | Kick, body, guard, control, speed, guts, stamina (the order of `item.dat` and IE3; read in the code that adds them up, 0x0207F754 on BEEF, 0x0207DF7C on YEEF, and seen on the player's sheet; an earlier version of this page had control and guard, stamina and guts the other way round): each 1 byte at level 1, 1 byte at level 99, 1 byte growth curve, 1 byte 0 |
| 0x2C | 4 × 4 | The 4 special techniques: technique id (2 bytes, `command.dat`), level it is learnt at (2 bytes; 100: not by level, probably a manual or an event) |
| 0x3C | 2 | The most the seven stats of a player of our team can add up to, training included (0: no end). Past it the game lowers them one after the other until they fit |
| 0x3E | 2 | ? |
| 0x40 | 2 × 3 | ? |

A stat is one byte once training is added (up to 50): past 255 it starts again from 0 (220 set in a mod shows 14), so
a mod should stop at 205.

The stat that leads each player matches the game: Axel Blaze's kick (18 → 79), Nathan Swift's speed (18 → 76).

## Player numbers: `data_iz/logic/fr/unitno.dat`

2 bytes a player, same order as `unitbase.dat`: the player's number ("uid") where the other tables name a player
(the teams). It is not the record number: Joseph King is record 20 and uid 21.

## Special techniques: `data_iz/logic/fr/command.dat`

512 records of 28 bytes; the record number is the technique id of `unitstat.dat`.

| Offset | Size | Field |
|---|---|---|
| 0x00 | 1 | Type: 1 dribble, 2 block, 3 shoot, 4 catch (the plain actions), 5 dribble, 6 block, 7 shoot, 8 catch (special techniques), 9 skill (passive: "Tir +", "Simulation"), 20 the game's own actions |
| 0x01 | 1 | ? |
| 0x04 | 2 | TP it costs ("Main céleste": 21) |
| 0x06 | 1 | Power ("Main céleste": 36, "La terre": 120); for a skill, another value |
| 0x07 | 1 | ? (0 in most techniques; 3, 5, 30... in 40 of them) |
| 0x08 | 1 | Element: 1 wind, 2 wood, 3 fire, 4 earth |
| 0x0A | 1 | Partners: 0 alone, 1 with one ("Tir puissance 2", "Attaque en duo"), 2 with two ("Triangle de la mort", "Eclair pulvérisant", "Triple main céleste") |
| 0x0B | 1 | What a partner must have: 0x0E a technique, 0x0F an element (the value in 0x0C); 0x17 (with 1) nothing; 0x51 to be one of the players of a list of `cmd_cond.dat` (below); 0x0A a value of the partner's byte 0x54 (probably `unitbase.dat` 0x54; meaning not known) |
| 0x0C | 2 | The partner's technique ("Tornade du dragon": 0x8F "Tornade de feu"; "Blizzard de la vouivre": 0x105 "Blizzard éternel"), element ("Feu glacé": fire for the wind player's, wind for the fire player's) or list ("Eclair pulvérisant": 20, "La terre": 27) |
| 0x0F | 1 | Capability flags: 1 a long shot, 2 a block that can stop a shot, 4 a shot that sends a rival's shot back (the game writes a B beside it, as for 2: Fire Tornado, Meteor). Read with the technique kind; not an order to offer the command unconditionally |
| 0x10 | 2 | ? (0x65 to 0x67 for most) |
| 0x14 | 2 | Name: index in `command.STR` (× 32 bytes) |
| 0x16 | 2 | Description: index in `command.STR` (× 32 bytes) |
| 0x18 | 4 | ? (a different number for each technique: the animation?) |

The French IE1 and IE2 cartridges give these flags to the same kinds: 10 long shots, 32 blocking techniques
and 44 (IE1) or 42 (IE2) shots marked 4 among named techniques. The game's own ARM9 tests the three
bits in each version (IE1 routines 0x0206FBD0, 0x0206FFE0 and 0x020733D4, IE2 0x02070BE4,
0x02070FF4 and 0x0207426C); overlay 15 also checks bits 1 and 4. The native interface reads the
same table and distinguishes the markers, instead of mistaking flag 4 on a shot for a block.
The flags do not prove that every move is offered in every match. Long shots and answers to a shot wait for a
switch in the match's work area: IE2 sets it at the start of each match (0x02062EC0, `+0x119E4`), IE1 only ever
clears it (0x020621B4, `+0x11918`), so in IE1 flags 1, 2 and 4 do nothing. No flag of these two games lets a
team-mate follow a shot: that is IE3's own (bit 8 of byte 0x13). See "Chained shots" in `MATCH-AI.md`.

How the game uses 0x0B (code at 0x02074CD4 of the French build): each player keeps two partners for each of his
techniques of several players (uids, kept in the save). In a match, a technique is offered when its partners are
on the field and meet the condition. When they are not, for 0x0E, 0x0F and 0x17 the game looks for other teammates on
the field who meet it ("Nouvelle galaxie", with no kept partners, was played by Mark with Shawn and Tori), but for
0x51 it does not: only the kept partners count, and both must be in the list and on the field.

### Partner lists: `data_iz/logic/fr/cmd_cond.dat`

64 records of 12 bytes, read by the game when a technique has 0x51 in `command.dat` 0x0B (the record number is
0x0C). The records whose byte 2 is not 1 serve other conditions, not known.

| Offset | Size | Field |
|---|---|---|
| 0x00 | 1 | How many of the uids count: 4 → 4, 5 → 3, 6 → 2, 7 → 1 |
| 0x02 | 1 | 1 for a list of players (the technique is refused otherwise) |
| 0x04 | 2 × 4 | Players (uids, `unitno.dat`); a partner must be one of them |

Record 20 ("Eclair pulvérisant", Jude's): Mark Evans, Axel Blaze, Seymour Hillman, Constant Builder (the last two
for the other team that has it). Record 27 ("La terre", Mark's): Mark Evans, Axel Blaze, Shawn Froste (uid 2338)
and Xene. Checked in the game (friendly match against Services secrets, 100 % save): Mark's kept partners for "La
terre" are Xene and Shawn; Xene was not in the team, and "La terre" was greyed even with Shawn and Axel near Mark.
With Axel as kept partner instead of Xene (written in memory for the test), "La terre" can be chosen, its scene
plays with Mark, Axel and Shawn, and Mark scores. `ie2_data.py export` lists these records as `partner_lists` and a technique's list as `"partner": {"list": n}`.

Technique names are changed with the text tool ([`IE2-TEXT.md`](IE2-TEXT.md), `command.str`), as they are text.

## Teams: `data_iz/logic/fr/team.pkb`

305 records of 320 bytes (`team.pkh` starts with "PackNum" and lists the teams' numbers).

| Offset | Size | Field |
|---|---|---|
| 0x00 | 32 | Name ("Raimon", "Royal Academy") |
| 0x20 | 2 | Team number (1 Raimon, 2 Royal Academy, 3 Occulte...): `number` in the export, what `games.dat` names as the opponent |
| 0x22 | 2 | Formation, probably: a number of `fmt.pkb` (Raimon 1, "4-4-2"; each "Néo" team has its team's, Kirkwood and "Bon vieux Kirkwood" both 9); the special matches (4 against 4) take theirs from `gamerule.dat` (0x06: 31, "(1-1-1)"), and changing this one does not change them |
| 0x24 | 2 | ? (0x68) |
| 0x26 | 2 | Kits: the first of the team's records in `data_iz/logic/wearset.dat` (Raimon 1, Royal Academy 5, Zeus 37). Checked in the game: with Zeus's 37, the opponent of the first match (team 70) wears Zeus's kit, on the field and in the portraits |
| 0x2C | 2 | ? (1) |
| 0x2E | 2 | Captain: a player uid (Raimon: Mark Evans, Royal Academy: Joseph King, Occulte: Johan Tassman) |
| 0x30 | 2 × 2 | Boots: two items of `item.dat` (Raimon: "Crampons Raimon" twice, Zeus: "Crampons Zeus"), perhaps the field players' and the goalkeeper's |
| 0x34 | 2 | Gloves: an item of `item.dat` ("Gants Raimon"; 300 of the 305 teams have boots, boots, gloves) |
| 0x36 | 4 | ? (20 each: levels?) |
| 0x40 | 8 × 32 | The places: player uid (2 bytes, 0: empty), shirt number (1 byte), place (1 byte, 1 to 32), ? (1 byte, 0 to 5), 0 (3 bytes) |

Royal Academy's places do not have Jude Sharp (uid 30).

## Formations: `data_iz/logic/fmt.pkb`

42 records of 1 568 bytes (`fmt.pkh`: "PackNum", then their numbers, 1 to 42).

| Offset | Size | Field |
|---|---|---|
| 0x00 | 2 | 0x618 (the size of the rest?) |
| 0x02 | 2 | 1 |
| 0x05 | | Name in full-width Shift-JIS ("４－４－２"; the minigames': "ミニゲーム廊下(１－１－１)") |
| 0x40 | 136 × 11 | The players, one block each: |

A player's block (136 bytes): byte 0 the role (1 goalkeeper, 2 defender, 3 midfielder, 4 forward: the four
"4" of "4-4-2" are the blocks of role 2; true of every formation whose name is three numbers, but 21 to 23 also
use 5 to 8, not understood), bytes 1-4 30 each, then 16 points of two `s32` (x, y from 0 to 4 095, perhaps the
places on the field for different places of the ball; the last two are (-489, -40) in every block). The
minigames' formations have 4 blocks, the rest empty.

Tried in the game: moving every point of formation 2 (the opponent's of the first match) or 1 (Raimon's) 900
nearer the other goal changes nothing in that match (same images at the kick-off and 2 000 frames later), so the
story's first match does not place its players from `fmt.pkb`. In a later match they are used: the points of
formation 24 (the Empereurs noirs', `team.pkb` 0x22) moved 1 300 nearer their own goal (all places but the
goalkeeper, the first 14 points) leave the last match of the story the same up to the kick-off, image for image,
and change the play from its first minute (the same inputs; without the mod, two runs give the same images all
through the match). Which point serves when is not known yet. `ie2_data.py` and `ie1_data.py` export each place's
role and 14 points (`formations[].places`) and apply the points of the places a JSON gives (a changed point from
-1 024 to 5 119: a few points of the game are a little off the field, as x -1 001 or 4 106).
`data_iz/logic/fmtsm.dat` (200 × 96 bytes) is the drawing of the Formation screen; the record is the formation's number.
Bytes 0-31: 16 small (x, y) pairs, the 11 spots (the goalkeeper at (80, 160), our goal at the bottom) then the bench's 5.
Bytes 32-95: 16 × 4, for each spot the ones the arrows go to (up, down, left, right, probably). The number of the team's
formation is at 0x22 of the story team's record in memory (`tables+0x17C`), seen changing with the one chosen in IE1. Both
files are the same in IE1 and IE2. Of the roles 5 to 8, our Players page counts 5 as a defender, 6 as one too when the
name's first number needs it, the others as midfielders: a guess that makes every name right.

## Kits: `data_iz/logic/wearset.dat`

484 records of 12 bytes, four a team (then one empty): byte 1 is 1 for the field players and 2 for the
goalkeeper, then two kits of each (byte 10: 1, 2 home; 3, 4 away, probably). `team.pkb` 0x26 names the first
record of a team. Byte 0 groups the records (1 for Raimon's, 31 for those of team 70), not the `team.pkb` number.

| Offset | Size | Field |
|---|---|---|
| 0x00 | 1 | Group of the records |
| 0x01 | 1 | 1 field players, 2 goalkeeper (5 in a few teams) |
| 0x02 | 2 | The shirt of the portraits. Checked in the game: with Zeus's (0x2E) in the four records of team 70, the opponent's portrait in the duels of the first match wears another shirt; the players on the field do not change |
| 0x04 | 2 | The kit of the players on the field (1 to 99: 1 for most field players, 21 to 23 for goalkeepers). Checked in the game: with 1 in team 70's records, its players on the field change colours; the portraits do not |
| 0x06 | 2 | ? (the same as 0x02 in 387 of 484 records) |
| 0x08 | 1 | ? (0 to 26); 0 in team 70's records changes nothing in the duel of the first match |
| 0x09, 0x0A | 1 + 1 | Kit number (1 to 4, sometimes more); 1 in 0x0A changes nothing in that duel |
| 0x0B | 1 | ? (1 in 457 records) |


## Matches: `data_iz/logic/games.dat`

512 records of 48 bytes, one a match (`data_iz/logic01/fr/` has other tables of the same names, which the story
does not open).

| Offset | Size | Field |
|---|---|---|
| 0x00 | 2 | The opponent: a team number (`team.pkb` 0x20). Checked in the game: the first match of the story (record 35, against "???", Cole Stoaker's team) is played against Zeus when it says 10 |
| 0x02 | 1 | ? (1) |
| 0x03 | 1 | The opponent's level. Checked in the game: a friendly match of M. Veteran (record 63, level 6) set to 60 brings the opponent's players to levels 60 and 61 (some players are one level above the match), with their FP, TP and stats; the first match of the story is at 1, the last friendly matches at 75 |
| 0x04 | 2 | The field the match is played on (0x37 to 0x78; 0x3F the most used). Checked in the game: the friendly match of record 63 (0x45, grass) set to 0x78 (record 37's) is played on snow |
| 0x06 | 2 | ? (0 or 403: 403 in the matches whose rule is a 4 against 4 one). 403 in the friendly match of record 63 changes nothing up to the kick-off (the same images) |
| 0x0A | 1 | The rule: `gamerule.dat` record 4 times this byte (1: rule 4, the 11-a-side matches; 26: rule 104, "Marquez 1 but en premier!"). Checked in the game: the friendly match of record 63 set to 2 makes the game copy rule 8 (0x06 = 0x2F, and its first half set to 600 in the mod) instead of rule 4 |
| 0x0B | 1 | ? (0 to 250, almost one value a match: 0x19, 0x1B... in the friendly matches of records 51 to 60). 0 instead of 0x2F in the friendly match of record 63 changes nothing in the first 1 200 frames of play |
| 0x0C | 1 | The half the match starts in: 1, or 2 in records 16, 24, 25 and 28 (matches of the story that start after a scene). Checked in the game: the friendly match of record 63 set to 2 kicks off with "2e mi-temps 00:00" on the top screen instead of "1re mi-temps" |
| 0x0D | 1 | Opponent filter, read once when the opposing team is built (ITCM 0x01FFC738, called from ov001 0x02116C48). 0 (story matches, records 1-44 and 101-282): opposing players you already have in your team, and their other versions (Shawn 0x919 and 0x921 when you have 0x922), are taken out of the opposing team; the filter is dropped when fewer than 4 players would remain. 1 (friendly matches and encounters, records 51-88, 300-325, 350-415, 500, 508-509): no filter, plus one more pass over the players (their field +0xB6, meaning not known). A non-zero byte at RAM 0x020CA39A has the same effect as 1 |
| 0x10 | 2 | Flags (0x80 in the 11-a-side matches, 0x121 or 0x1A1 in the 4 against 4 ones). Bit 0 (0x01): no "Raimon VS ..." screen before the kick-off; set in the 4 against 4 matches and in the four that start in the second half. Checked in the game: 0x81 in the friendly match of record 63 goes from the talk straight to the field (the top screen at 00:00), where 0x80 shows the two badges first. Bits 1 (0x02), 5 (0x20) and 6 (0x40) change nothing in the first 1 200 frames of play there |
| 0x12 | 2 | The music: sequence P*n* of the sound archive (`tools/ie2_music.py list`). 11 in most 11-a-side matches (P11 "Vifs comme l'éclair"), 10 in the 4 against 4 ones (P10 "La force de Raimon"), 5 against Zeus (P05 "L'affrontement divin"), 17 to 19 against the aliens. Checked in the game (`NTR_LOG_MUSIC=1`): the friendly match of record 63 plays `p11`; set to 18, it plays `p18` ("Epsilon - Déchaînement de flammes") |
| 0x14 | 4 | The script of the match: an id (0x016E5D11...) of `data_iz/script/fr/mch.pkb`, with its texts in `mcht.pkb` (both indexed by their `.pkh`: id, offset, size, 12 bytes from 0x30; LZ77-compressed), what is said before the kick-off. 0x016E5D75 is shared by most 4 against 4 matches. Checked in the game: the friendly match of record 63 (0x016E5D4F: Mark, "Je m'attends à un match exceptionnel!") with record 65's script (0x016E5D51) has Mark say "S'il vous plaît, entraînez-vous avec nous!", then is played as before |
| 0x1C | 2 | ? (0 to 15, 2 to 13 for the 4 against 4 matches; 15 instead of 2 in the first match changes nothing in its first 5 600 frames, the route of `test_ie2_match1.py`; 21 instead of 12 in the friendly match of record 63 does not change the rule the game copies from `gamerule.dat`, so it is not the rule's number; the rule is 0x0A). It seems to follow the progress of the story (2 in the first matches, 15 after the end; 5 in all the friendly matches of records 51 to 86); 15 instead of 5 in the friendly match of record 63 changes nothing in the first 1 200 frames of play |
| 0x1E | 2 | Flags (2, 8, 0x18). Bit 3 (0x08): long shots, the button T (0x0206E910); only 4 of IE1's 512 records have it. 0x18 instead of 8 in the friendly match of record 63 changes nothing in the first 1 200 frames of play (every image the same) |
| 0x2E | 2 | The match's number |

The game copies the record of the match being played to 0x020E891C (RAM), just before its rule (0x020E894C).
`ie2_data.py` exports, for every match with an opponent, `opponent`, `level`, `field`, `rule` (the number of the
`gamerule.dat` record, so a multiple of 4), `start_half` (1 or 2), `vs_screen` (true or false: bit 0 of 0x10),
`music` (with `music_track`, "P11"), `script` and `opponent_filter` (true when 0x0D is 0), and applies them;
a field, a rule, a music or a script must be one that the game has (a rule record that is not empty; the field,
music and script of another match), so that a mod never points the game at nothing.

## Match rules: `data_iz/logic/fr/gamerule.dat`

256 records of 72 bytes. Records 0 to 52 (every 4th) are 11-a-side rules; 80 to 124 are the 4 against 4
rules, with their objective: a match names its rule in `games.dat` 0x0A, a quarter of the record's number. The
game copies that record and the three after it (288 bytes; the three are empty in every rule of the cartridge) to
0x020E894C (RAM), the match's work area 0x020E8720 + 0x22C (ITCM 0x01FFBA40, `0x120 * n` from the file). IE1's
`gamerule.dat` has the same records and values.

| Offset | Size | Field |
|---|---|---|
| 0x00 | 1 + 1 | The player's side's objective: a kind and a count (signed) |
| 0x02 | 1 + 1 | The opponent's objective, the same way |
| 0x04, 0x05 | 1, 1 | ? (0 or 1; 0, 4 or 6) |
| 0x06 | 2 | Flags, tested bit by bit by the match code (getters 0x0206FEC4 to 0x0206FFB8: bits 0x02, 0x04, 0x08, 0x10, 0x20, 0x1000 and 0x4000 are "on" when set, 0x80, 0x100, 0x200 and 0x2000 when clear; 0x400 for the player's side and 0x800 for the opponent's; the game sets and clears 0x0C, 0x10 and 0x20 during a match). 0x23 in most 11-a-side rules, 0x3F, 0x323, 0x21 in others; 0x6361 in the training match, 0x73A1 in "Marquez 1 but en premier!", 0x7F81 in "Interceptez le ballon!". The parts of the match, read by 0x0206E288, which gives the period that follows: 0x02 a second half, 0x04 extra time, 0x08 its second half, 0x10 a shoot-out (record 4, the friendlies: 0x23; record 16, the cup of the story: 0x3F). The other bits are read in many places of the match code, not yet named |
| 0x08 | 2 | The length of the first half: 1 800 in the 11-a-side rules. Checked in the game: the friendly match against the Services secrets (games.dat record 63) uses rule 4 (records 4 and 44 are the same; changing them to two different values shows rule 4 copied); at 600 its half time comes at 11:30 on the clock. In the 4 against 4 matches it is the time on their clock, in seconds: 900 is "Temps 15:00"; checked in the game, 60 in rule 92 starts a random match at "Temps 01:00" |
| 0x0A | 2 | ? (900 in the 11-a-side rules; the same as 0x08 in the 4 against 4 ones). Not the second half: checked in the game on the last match of the story (Empereurs noirs, rule 4) with a first half of 600, the second half ends at the same time on the clock with 300 and with 900 here, every image of the match the same |
| 0x0C, 0x0D | 1, 1 | ? (11 and 11, 4 and 4). Not the players on the field: 9 and 7 in rule 4 leave the friendly match with the same players. Never read during an 11-a-side match, from its loading to the end of the first half (`NTR_WATCH`, below) |
| 0x0E | 1 | ? (7 in the 11-a-side rules, 0 in the others); never read during an 11-a-side match either |
| 0x0F | 1 | ? (2 in the rules where both sides have the kind `lead`, else 0); read by the code that checks the objectives (0x0206E0E8 returns from it) |
| 0x10 | 1 | ? (0 to 4 in the 4 against 4 rules, one value per objective text) |
| 0x20 | | The objective's text in the 4 against 4 rules, shown under "Condition de victoire" |

The kinds of objectives, read by the match code with 0x0206FFCC (the kind, byte `2 * side`) and 0x0206FFD4 (the
count, signed byte `2 * side + 1`), named here from the texts of the rules that use them. Checked in the game: a random
4 against 4 match in the forest of Mount Fuji (rule 92, "Interceptez le ballon!": `steal` 1 against `hold`), first half
set to 60 ("Temps 01:00"), Raimon not touching the ball: "Défi perdu!" at 00:00; with the objectives turned round
(`hold` against `steal` 99) and everything else the same, "Défi remporté!" and "Victoire!" at 00:00.

| Kind | Name in `ie2_data.py` | Rules |
|---|---|---|
| 1 | `goals` | count 1 on both sides: the 11-a-side matches and the training match (the most goals when time is up) |
| 6 | `lead` | lead by *count* goals: "Marquez 1 but en premier!" (1 and 1), "Gagnez avec 2 buts d'écart!" (2 and 2), "Marquez 1 but avant la fin!" (the player's side) |
| 7 | `hold` | count 0: still standing when time runs out; the other side of "Marquez 1 but avant la fin!", "Interceptez le ballon!", and the player's side of "Défendez le but jusqu'au bout!" and "Conservez le ballon!" |
| 8 | `steal` | take the ball *count* times: "Interceptez le ballon!" (the player's side), the opponent of "Conservez le ballon!" |

`hold` and `steal` in an 11-a-side match of the story (seen in IE2, chapter 5, New Royal Academy): `hold` is won only
when the time is up, and with extra time and the shoot-out in the flags (0x04, 0x08, 0x10) the match went on to them, so
`apply` clears the three when one side holds (the game's own rules with a hold have none). At 0-0 the side that held won
and the story went on; the opponent's `steal` 1 gave the usual defeat scene. Not seen: `hold` while behind. **Not in
IE1**: its story reads the score after the match (chapter 5, Otaku). At 0-0 both objectives left a black screen for
good, at 0-2 "Victoire !" was followed by the end of the game. `ie1_data.py` keeps the flags, and the launcher does not
offer the two objectives in the 11-a-side matches of IE1.

How the readers were found: `NTR_WATCH=020E891C:336` (DEVELOPMENT.md) logs every read and write of the match's record
and rule. During the match against the false Empereurs noirs (record of the story with rule 4), from its loading to
9 minutes of play, the game read 0x00-0x03 (through 0x0206FFCC), 0x04, 0x05, 0x06 (in more than forty places), 0x08
and 0x0A, and never 0x0C, 0x0D or 0x0E; to the end of a first half shortened by a mod, 0x0F once as well.

`ie2_data.py` (and `ie1_data.py`) exports the rules in use (`rules`: `objectives`, two `{"kind", "count"}`, the
player's side first; `flags`; `first_half`; `time_0a`; `bytes_0c`; `text`) and applies `first_half` and
`objectives` (a kind of the table, or its number, and a count from 0 to 99). The text is not changed with them: a
mod that gives a rule another objective changes its text with `tools/ie2_text.py`.

## Items: `data_iz/logic/fr/item.dat`

1 024 records of 48 bytes; the name in the first 32 bytes (translated with `tools/ie2_text.py`, `item.dat:<offset>`).

| Offset | Size | Field |
|---|---|---|
| 0x21 | 1 | Kind: 1 drink, 2 food, 3 meal, 11 a thing of the story, 12 a key, 14 a formation, 15 a manual of a technique, 17 a tactic (the placement of the four players in the street challenges: Menu › Formation › Challenge), 21 shirt, 22 boots, 23 gloves, 24 bracelet, 25 pendant |
| 0x22 | 2 | What it does: the technique a manual teaches (`command.dat`; 262 of the 273 manuals carry the technique's name), how much a drink or food gives back (999: all), the equipment's own number (0x4001...) |
| 0x24 | 2 | The price: 25 for the mineral water, 1 300 for the manual of "Tornade noire"; the shops hold no price of their own. Checked in the game: with 5 for the mineral water, the Goal-Marché of Inazuma sells it at 5 |
| 0x2A | 2 | Its number among those of its kind: for a formation, the line of `fmtsm.dat` (IE1) |
| 0x2E | 2 | The line of `item.STR` (32 bytes a line): what the game says of it (IE1) |

What a worn thing gives, in IE1: the last ten bits of 0x22 are its line in `i_detail.dat` (16 bytes a line): FP and TP
(2 bytes each), then one signed byte for each of kick, body, guard, control, speed, guts and stamina, from 0x04. Checked by putting
the 86 pairs of boots, gloves and accessories of the lists on a player: each stat moved by exactly that.

## Shops: `data_iz/logic/fr/shop.dat`

64 records of 64 bytes: the numbers of the items the shop sells (32 `u16`, 0 for none). The name of shop *k* is
line *k* of `shopname.dat` (lines end with CR LF; line 0 is a Japanese placeholder). Shop 3, "Goal-Marché - Inazuma",
sells milk, mineral water, sports drink, rice ball, cereal bar and energy bar.

## The search for players: `data_iz/logic/fr/usearch.dat`

2 400 records of 56 bytes, one a player (in another order than `unitbase.dat`): what the recruiting search shows
and sorts by.

| Offset | Size | Field |
|---|---|---|
| 0x00 | 16 | The short name again, as `unitbase.dat` 0x20 (all 2 063 players with a record): the index and the search sort by it |
| 0x10 | 24 | Name, as `unitbase.dat` |
| 0x28 | 1 | Element, the same as `unitbase.dat` 0x5A (all 2 400) |
| 0x2A | 2 | The player's uid (`unitno.dat`; all 2 400) |
| 0x2C | 1 | The player's price: a line of `HeadhuntData.dat` and `ScoutData.dat` (from 1, see below) |
| 0x2D | 1 | Position, 1 GK to 4 FW (`unitbase.dat` 0x55 / 2; 0 for 661 players) |
| 0x2E, 0x2F, 0x30, 0x34 | | ? (perhaps where and how a player is recruited) |

The names are those of `unitbase.dat` for all 2 400 records (23 bytes at most); 2 064 players have a record, some
several. `ie2_data.py` shows the short name kept here as `nickname` and, on `apply`, writes the name, short name,
element and position of each player it changes to all its records here (`usearch.dat.bps`); so does the launcher's editor.

## Recruitment prices: `data_iz/logic/HeadhuntData.dat`, `data_iz/logic/ScoutData.dat`

A `u16` count (120 in HeadhuntData.dat, 255 in ScoutData.dat), then a line of two `u16` each: the level the
player joins at and the cost in friendship points. Lines are numbered from 1 by `usearch.dat` 0x2C (a player's
"price"). HeadhuntData.dat serves the transfers (caravan, "Transfert", overlay 19); ScoutData.dat the search by
place (overlay 40, its table at 0x3C4 of its work area, read as `price - 1`).

Checked in the game: Martin Ursus (price 20) shows level 8 and 90 points in the transfer screen, line 20 of
HeadhuntData.dat (8, 90); with line 20 set to (33, 11) by a mod he shows level 33 and 11 points. Changing every
line of ScoutData.dat leaves that screen as it is. Gerald Pourer (price 222), recruited by place at level 14 for
50 points (journal), is line 222 of ScoutData.dat (14, 50).

`ie2_data.py` exports each player's `price` and the two tables (`transfer_prices`, `search_prices`: `id`,
`level`, `cost`) and applies the tables.

## Next

- The fields marked "?": compare in the game (status screen, matches) after changing each one.
- The items (`item.dat`, already read by the translation tools for the names),
  the rest of `usearch.dat` (0x2E to 0x34).
- The matches in the launcher's editor: its Matches tab (launcher 0.1.20) changes the opponent.
- Teams in the launcher's editor (its Editor tab, launcher 0.1.16, edits the players and the special
  techniques with these formats and saves the "editor" mod, BPS patches like `apply`).
