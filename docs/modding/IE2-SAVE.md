# IE2's save file

What is known of the save of *Inazuma Eleven 2* (French cartridges `BEEF` Tempête de Feu / `BEBF` Tempête de Glace;
English `BEEP` Firestorm / `BEBP` Blizzard, Italian `BEEI` Tempesta di Fuoco / `BEBI` Bufera di Neve and Spanish `BEES`
Tormenta de Fuego / `BEBS` Ventisca Eterna all share the same `INAZUMA2_12_EU` layout, header, summary and fields with
their own game code at `0x14` and localized text), for a save editor. Found by comparing saves of one playthrough made
by the project's bot at successive points of the story (84 saves from chapter 2 to chapter 8, some one match or one
chest apart: matches won and lost, players joining, items found), with the game's tables ([`IE2-DATA.md`](IE2-DATA.md))
to recognise players, items and techniques. No save is in this repository. All numbers are little-endian; offsets are
from the start of the file.

**Confirmed**: seen changing the way the name says in the whole series, or checked against the game's tables in every
save. **Guessed**: a reading that fits what was seen but was not proved. "?" : not understood.

```sh
python3 tools/ie2_save.py info my.sav --game build/ie2fr.pak      # the fields as JSON (names with --game)
python3 tools/ie2_save.py set my.sav edited.sav money=5000 item.1=20
python3 tools/ie2_save.py set my.sav edited.sav player.1.level=30 --game build/ie2fr.pak
```

`set` only changes the confirmed fields below (money, friendship, item counts, a player's experience or level),
refuses any other, never writes over its input and computes the three CRCs again. Checked in the game (French
version, a chapter 8 save): money, friendship points, an item count and players' levels raised and lowered with `set`,
then "Continuer": the game takes the save, the menu shows the new money, friendship and levels (the team level is the
new mean), the inventory the new count; saved again in the game, `info` reads the same values and right CRCs. A
player's current FP and TP (+0x34, +0x36) are left as they are: the game keeps them below the new level's maximum
(a lowered player shows them full). Keep the original all the same.

## The file

The cartridge's 64 KiB EEPROM (the engine's `.sav`, decision 0004: the chip's raw image), 65 536 bytes.

| Range | What |
|---|---|
| 0x0000-0x003F | Header (CRC32 at 0x00) |
| 0x0040-0x00BF | Summary: what the load screen shows (CRC32 at 0x40) |
| 0x00C0-0x7F4B | The game's data (CRC32 at 0x44) |
| 0x7F4C-0xD2EB | The teams received in Contact Mode ([`SHARED-TEAMS.md`](SHARED-TEAMS.md); CRC32 at 0x8C, not read when that is 0) |
| 0xD2EC-0xFFFF | Not used: 0xFF |

There is one game a cartridge (no second copy, no slots). A cartridge where no game was saved yet has the header
(0x24 = 0) and 0xFF from 0x40.

### Checksums (confirmed)

Three standard CRC32 (reflected, polynomial 0xEDB88320, `zlib.crc32`), right in all the saves:

| Stored at | Over | Note |
|---|---|---|
| 0x00 | 0x04-0x3F | the header |
| 0x40 | 0x44-0xBF | the summary, which holds the next one: compute it last |
| 0x44 | 0xC0 to 0x40 + the size at 0x4C (0x7F0C, so to 0x7F4B) | the game's data |

An editor writes the data, then the CRC at 0x44, then the one at 0x40 (and the one at 0x00 if the header changed).

## Header (0x00)

| Offset | Size | Field |
|---|---|---|
| 0x00 | 4 | CRC32 of 0x04-0x3F (confirmed) |
| 0x04 | 16 | "INAZUMA2_12_EU" (IE1 has "INAZUMA_11..." with the same layout, per the engine) |
| 0x14 | 4 | Game code: "BEEF", "BEBF" (French), "BEEP", "BEBP" (European); the magic at 0x04 is the same |
| 0x18 | 4 | 04 0A 15 19 in every save (a version or a date?); copied at 0x48 |
| 0x1C | 4 | 0x40: where the game's block starts (guessed) |
| 0x20 | 4 | Constant (0x133E8D02) ? |
| 0x24 | 4 | 1 once a game was saved, 0 on a new cartridge (confirmed on one sample) |
| 0x28 | 4 | Bits that are only ever set as the story goes on (14 changes in the series: 0x00F8003F at the start of chapter 2, 0xFFF87FFF in chapter 8). Kept in the header, so perhaps something of the cartridge rather than of the game (teams unlocked for the wireless matches?) : guessed |
| 0x2C | 4 | 0, then 1 from the end of chapter 7 ? |

## Summary (0x40)

What the engine and the launcher already read (`runtime/src/savedata.cpp`).

| Offset | Size | Field |
|---|---|---|
| 0x40 | 4 | CRC32 of 0x44-0xBF (confirmed) |
| 0x44 | 4 | CRC32 of the game's data (confirmed) |
| 0x48 | 4 | Copy of header 0x18 |
| 0x4C | 4 | 0x7F0C: the size of what the game wrote from 0x40 (guessed; constant) |
| 0x50 | 4 | Play time in frames (1/60 s), the same as 0x4DC (confirmed) |
| 0x54 | 1 | Chapter, the same as 0x50A (confirmed) |
| 0x55 | 1 | Team level: the mean of the levels of the players of the team list (0x3FF8), halves rounded up (confirmed: all 84 saves) |
| 0x56 | 1 | How many players the team list (0x3FF8) has (confirmed) |
| 0x57 | 1 | Members (rises by one when a player joins; players who left the caravan are not counted, but their records stay; how the game counts them was not found) |
| 0x58 | 4 | Money, the same as 0x4D4 (confirmed) |
| 0x5C | 24 | The player's name (Shift-JIS), the same as 0x4C0 |
| 0x74 | 16 | Team name ("Raimon") |
| 0x85 | 1 | Area (the same as 0x4EC, guessed: the place shown with the save) |
| 0x90 | 4 | Constant (0x53A0) ? |
| 0x94 | 4 | Number of saves: one more each time (confirmed, apart from saves made after reloading an older one) |
| 0x98 | 2 × 4 | Four player uids, the same as 0x4038: Mark first (guessed: the faces of the load screen) |

## The game's data (0xC0)

Parts of it are copies of the game's memory: from 0xC0 to about 0x1000 the save offset plus 0x020CA370 is the RAM
address (inventory at 0x020CA430, compared with savestates), and from 0x4DC0 the offset plus 0x020CEE98 (the place's
label and name, `NTR_PLACE_LABEL` 0x020D3FC8 and `NTR_PLACE_NAME` 0x020D4008 in `game_ie2fr.h`).

### Inventory (confirmed)

| Offset | Size | Field |
|---|---|---|
| 0xC0 | 1 × 1 024 | How many of each item the team has: byte *n* is item *n* of `item.dat` |

Every chest, drop and reward of the series is a +1 on the right item: after the won match against Fauxshore (save 75),
"Maillot Fauxshore" (529) and "Chaussures du soir" (584) +1; the "Cahier caché" (94) of the story +1 when it is
given. The equipment, formations and tactics the team owns are counted there too. 99 is the most seen (item ids 316 to 320, reserved by the game, at 99 in
an edited save, roadmap 1.7.c-8); `ie2_save.py` keeps counts from 0 to 99.

### Money, play time, place

| Offset | Size | Field |
|---|---|---|
| 0x4C0 | 16? | The player's name, as 0x5C |
| 0x4D4 | 4 | Money (confirmed): up after every won match (+148, +219, +429... with the match's rewards), down a little after lost or fled encounters; copied at 0x58. Shown by the menu as "Motivation ... Pts" (French version; prestige points in English): confirmed in the game with an edited save |
| 0x4D8 | 4 | Friendship points (confirmed: the menu shows the value as "Amitié ... Pts" under the money, checked with an edited save; a second currency moving with the first, 1/5 to 1/8 of it) |
| 0x4DC | 4 | Play time in frames, as 0x50 (confirmed) |
| 0x4EC | 1 | Area, as 0x85 (guessed; 0x18 to 0x25 seen) |
| 0x4EE, 0x4F0 | 1, 2 | Change with the area: a place or a position ? |
| 0x4F8 | 4 | Story bits, only set (0x08, 0x18, 0x38, 0x78, 0x478, 0x4F8 from chapter 2 to 8) : guessed story flags |
| 0x50A | 1 | Chapter (confirmed, as 0x54) |
| 0x530-0x543 | 4 × 5 | Counters that only grow (matches won, lost...?) |
| 0x5130 | 16 | Label of the place ("mr15b01_mn"), as `NTR_PLACE_LABEL` (confirmed: follows the map) |
| 0x5170 | 32 | The place's name, the game's letters ("Mary Times Memorial") (confirmed) |
| 0x5190 | 4 × 4 | Change with the place: the position ? |
| 0x51A2 | 16 | "Objectif" |
| 0x51B2 | 64 | The current objective, the game's letters ("Préparez-vous au match contre Mary Times!") (confirmed) |
| 0x5250 | 16 | The map the game was saved on ("mr15b01") (confirmed) |
| 0x5270 | 16 | The map before it ("globalmap") |

The bytes from 0x500 to 0x1000 that change only a few times in the series (0x617-0x680, 0x6B8-0x6FF, 0x875-0x8D7,
0x910-0x957) look like bit fields set once (chests opened, events seen): not decoded.

### Players (0x13F8)

100 records of 0x70 bytes, from 0x13F8 to the team record (0x3FB8), one for each player the team has had (players
who left stay). Read in the save routine on 2026-12-22 (`Team_Save`, `0x0206EA80`: it clears 0x2BC0 bytes there and
stops at 100). The three records just before, at 0x12A8, are not in the team: they are the story players who are away
(`players_away` in `runtime/game/layout/ie2.tsv`; in the series Nathan, Tod and Kevin, from chapter 6). The game copies a
player there when he leaves (`0x0216325C`, ov015) and back when he returns (`0x0216D548`, ov040), and nothing seen in
those two clears the old record: after his return a player may be in both, and only the one of the list counts. This page
said 103 records from 0x12A8 before. 16 were in use at most in the series. A record is free when
its uid is 0. A new player takes a record in the middle and the next ones move down (Darren, chapter 7).

| Offset | Size | Field |
|---|---|---|
| 0x00 | 4 | Experience (confirmed): grows after won matches, by the same amount for the players who played together (59, 68, 175...) |
| 0x04 | 2 | The player's uid (`unitno.dat`) (confirmed: Mark Evans 1, Darren LaChance 2381 when he joins) |
| 0x0A | 1 | Grows by one with each match the player plays (Mark 5 to 77; a player off the team stops) : matches played, guessed |
| 0x0E | 2 | 403 for all but one player (420) ? |
| 0x10 | 2 | 151 in every record ("Crampons Raimon": the boots?) ? |
| 0x34 | 2 | FP now (confirmed as FP: 36 at level 1 for Mark, whose FP starts at 37; lower right after a match) |
| 0x36 | 2 | TP now (41 at level 1 for Mark, whose TP starts at 41) |
| 0x38 | 2 × 6 | Special techniques the player knows (`command.dat` ids; 0: none). Confirmed: Mark 162 "Main céleste", 182 "Main magique"; Nathan Swift 102, 101 as in `unitstat.dat` |
| 0x4A | 1 | Level (confirmed: the level that the experience gives on the player's curve, in all 1 154 records of the series) |
| 0x4B | 1 | 1 for the first Raimon players, 12 to 42 for most of those who joined later ? |
| 0x4F, 0x50 | 1, 1 | 1 for most players from chapter 7, 0 for those who left and for a player who just joined ? |
| 0x4F | 1 × 7 | What training added to each stat, signed (-78 to 50 seen), in the order of `unitstat.dat` 0x10: kick, body, guard, control, speed, guts, stamina (the player's sheet is the stat of the level plus this). The line above read its first two |
| 0x57 | 1 | The place in the team, 1 to 16; 0 in the reserve (10 players have one in the saves of chapters 7 and 8, where the game says « Il faut au moins 11 joueurs ») |
| 0x58 | 1 | The rank in the team, 0 in the reserve; the records are put in the order of the pitch and it is counted again when the Players page is left (seen in both games, with the DS's page and the port's) |
| 0x61 | 4 | The low bytes of `unitstat.dat` 0x3E, 0x40, 0x42, 0x44 of the player (meaning not known) |

**Levels.** A player's level is not free: it is the one his experience reaches in `data_iz/logic/lvup_exp.dat` (16
curves of 98 `u32`, the experience needed for levels 2 to 99; curves 1 to 7 hold values, curve 0 is another table) on the
curve given by `unitbase.dat` 0x40 (1 to 6, the "?" of [`IE2-DATA.md`](IE2-DATA.md)). Checked in every record of
every save; the summary's level (0x55) is then the rounded mean of the team list's levels. `ie2_save.py` sets the
experience to the first point of the asked level, writes the level and the summary's level again. The seven stats
are not stored: they follow from the level and `unitstat.dat` (kick 13 → 72 for Mark), apart from what training
adds (0x4F of the record). FP and TP now are not changed by the tool (the game fills them when the team rests).

### The team (0x3FB8)

Laid out like a record of `team.pkb` ([`IE2-DATA.md`](IE2-DATA.md)): the name (32 bytes, "Raimon"), 0x20 the team
number (1), 0x22 the formation (1), 0x2E the captain (1, Mark), 0x30 boots (151, 151), 0x34 gloves (201)... then:

| Offset | Size | Field |
|---|---|---|
| 0x3FF8 | 2 × 16 | The team list: player uids in order (0: an empty place), Mark first. Its count is 0x56 and its levels give 0x55 (confirmed) |
| 0x4038 | 2 × 4 | The four uids copied at 0x98 |

From 0x40D4, records of 0x40 bytes with a player uid in some: not understood. From 0x46C8, records of 0x30 bytes that
change at almost every save (characters on the map?): not understood.

The full table, with where each part lives in memory: `runtime/game/layout/ie2.tsv` ([`SAVE-FILES.md`](SAVE-FILES.md)).

## Not found yet

- Recruiting: which players can be recruited, the scouting lists (the friendship points, 0x4D8, are what it costs).
- The settings (text speed, sound): no byte changed in the series where a setting would, and the bot never opened the
  options; to compare two saves made with one setting changed.
- Tactics and formations equipped, each player's equipment, the partners kept for techniques of several players
  (uids, roadmap 4.1.b: "kept in the save"), story flags and chests in detail.
- Saves of *Tempête de Glace* (`BEBF`), and how the game reacts to a wrong CRC.

To go further: make two saves one action apart (buy one item, change one setting, put a player on the bench) and
compare them; `tools/ie2_save.py info` gives the fields known so far.
