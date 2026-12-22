# IE1's save file

What is known of the save of *Inazuma Eleven* (European cartridges: `YEEF` French, `YEEP` English, `YEEI` Italian,
`YEES` Spanish; magic `INAZUMA_11_EU`), for a save editor. Japanese cartridges (`YEEJ`, magic `INAZUMA_ELEVEN\0`) use
a 3-slot layout (`0x5540` bytes per slot at `0x0040`, `0x5580`, and `0xAAC0` with active flags at `header[0x24..0x27]`
and a 32-byte Shift-JIS area/team name at `block + 0x34`): `runtime/src/savedata.cpp` (`1.7.c-24`) reads all three
summary slots for the launcher, Discord presence, and achievements, while full save editing below targets the European
layout. Found from the game's save serializer and loader in `arm9.bin` (identical across `YEEF`, `YEEP`, `YEEI` and
`YEES` except for the RAM BSS base shift) and verified live in the French game (`YEEF`) against the game's data tables
([`IE1-DATA.md`](IE1-DATA.md), [`IE2-DATA.md`](IE2-DATA.md)). No save is in this repository. All numbers are
little-endian; offsets are from the start of the file.

**Confirmed**: verified in the game's serializer/loader and live in-game (edited, loaded through "Continuer", checked
in the menus and RAM, and re-saved cleanly with valid CRCs). **Guessed**: a reading that fits the data and IE2's
layout but was not independently exercised in-game. "?": not understood.

```sh
python3 tools/ie1_save.py info my.sav --game build/ie1.pak      # the fields as JSON (names, kinds, levels with --game)
python3 tools/ie1_save.py set my.sav edited.sav money=5000 friendship=1000 item.1=20 --game build/ie1.pak
python3 tools/ie1_save.py set my.sav edited.sav player.1.level=25 --game build/ie1.pak
python3 tools/ie1_save.py set my.sav edited.sav sound=1 b_button=1
```

`set` verifies all checksums before editing, only changes the confirmed fields below (money, friendship, item counts,
a player's experience or level, and System settings), refuses `YEEJ`, invalid CRCs, unknown or locked story/key items
(with `--game`) and unconfirmed fields, never writes over its input, and recomputes the three CRCs. Checked live in
the French game (`YEEF`): money (`12345`), friendship (`6789`), item counts (`Eau minérale` 42, `Crampons Raimon` 50),
Mark Evans raised to level 25 (mid-level XP `2768`, "Suivant 366" matching `lvup_exp.dat` curve 6) and lowered to
level 5 (`xp = 30`, "Suivant 15"), and System settings (`0x9CA = 1`, `0x9CB = 1`, then back to `0`, `0`), loaded via
"Continuer" without warning and re-saved in-game with matching CRCs and values. Current FP and TP (`+0x34`, `+0x36`)
are left untouched (the game clamps them below the new level's maximum and fills them on rest). On load, IE1 also
teaches any level-up technique from `unitstat.dat` whose learn level is reached (raising Mark to 25 taught technique
`146`, "Tir grenade", at `+0x38`).

## The file

The cartridge's 64 KiB EEPROM (raw chip image, decision 0004), 65 536 bytes (`0x10000`).

| Range | What |
|---|---|
| 0x0000-0x003F | Header (CRC32 at 0x00) |
| 0x0040-0x00BF | Summary: what the load screen shows (CRC32 at 0x40) |
| 0x00C0-0x7E03 | The game's data, `0x7D44` bytes (CRC32 at 0x44; size from 0x40 at 0x4C is `0x7DC4`) |
| 0x7E04-0xD013 | Optional extra block (`0x5210` bytes, CRC32 at 0x8C when non-zero; `0xFF` when unused) |
| 0xD014-0xFFFF | Unused: `0xFF` |

There is one save per cartridge (no second copy, no slots). A blank cartridge with no saved game yet has the header
(`0x24 = 0`) and `0xFF` from `0x40`.

### Checksums (confirmed)

Standard reflected CRC32 (polynomial `0xEDB88320`, `zlib.crc32`):

| Stored at | Over | Note |
|---|---|---|
| 0x00 | 0x04-0x3F (`0x3C` bytes) | Header |
| 0x40 | 0x44-0xBF (`0x7C` bytes) | Summary, which holds `0x44` and `0x8C`: compute after `0x44` |
| 0x44 | 0xC0-0x7E03 (`0x7D44` bytes: `0x40 + u32[0x4C]`) | Main game data (`u32[0x4C]` must equal `0x7DC4`) |
| 0x8C | 0x7E04-0xD013 (`0x5210` bytes: `u32[0x90]`) | Optional extra block: checked on load only when `u32[0x8C] != 0` |

An editor writes the body changes, then the CRC at `0x44`, then the summary CRC at `0x40`, then the header CRC at
`0x00` (leaving `0x8C` and `0x7E04-0xD013` untouched).

## Header (0x00)

| Offset | Size | Field |
|---|---|---|
| 0x00 | 4 | CRC32 of `0x04-0x3F` (confirmed) |
| 0x04 | 16 | `"INAZUMA_11_EU\0\0\0"` (confirmed across `YEEF`, `YEEP`, `YEEI`, `YEES`) |
| 0x14 | 4 | Game code: `"YEEF"` (French), `"YEEP"` (English), `"YEEI"` (Italian), `"YEES"` (Spanish) (confirmed) |
| 0x18 | 4 | `04 0A 15 19` (`0x19150A04`), checked on load and copied at `0x48` (confirmed) |
| 0x1C | 4 | `0x40`: where the summary block starts (confirmed: checked `== 0x40` on load) |
| 0x20 | 4 | Constant (`0x905DD32C` on `YEEF`) ? |
| 0x24 | 1 | `1` once a game is saved, `0` on a new cartridge (confirmed: checked on load) |

## Summary (0x40)

Read by the engine and the launcher (`runtime/src/savedata.cpp`).

| Offset | Size | Field |
|---|---|---|
| 0x40 | 4 | CRC32 of `0x44-0xBF` (confirmed) |
| 0x44 | 4 | CRC32 of `0xC0-0x7E03` (confirmed) |
| 0x48 | 4 | Copy of header `0x18` (`0x19150A04`), checked on load (confirmed) |
| 0x4C | 4 | `0x7DC4`: size of summary + body (`0x80 + 0x7D44`), checked `== 0x7DC4` on load (confirmed) |
| 0x50 | 4 | Play time in frames (1/60 s), same as `0x4DC` (confirmed) |
| 0x54 | 1 | Chapter (`> 10`: story finished), same as `0x50A` (confirmed) |
| 0x55 | 1 | Team level: mean of active lineup (`0x3E4C`) levels, halves rounded up (`(sum + n // 2) // n`) (confirmed) |
| 0x56 | 1 | Active lineup count: number of non-zero UIDs in `0x3E4C` (confirmed) |
| 0x57 | 1 | Total members (confirmed) |
| 0x58 | 4 | Money, mirrored from `0x4D4` (confirmed) |
| 0x5C | 24 | Player name (Shift-JIS, NUL-terminated), copied from `0x4C0` (confirmed) |
| 0x74 | 16 | Team name (NUL-terminated, `"Raimon"`), copied from `0x3E0C` (confirmed) |
| 0x85 | 1 | Area, same as `0x4EC` (confirmed) |
| 0x88 | 4 | Copy of body `0x4E4` ? |
| 0x8C | 4 | Optional CRC32 of the `0x5210`-byte extra block at `0x7E04` (`0` when unused) (confirmed) |
| 0x90 | 4 | `0x5210`: extra block size, checked `== 0x5210` on load (confirmed) |
| 0x94 | 4 | Save counter (read before incrementing on save, so `0` on the first save) (confirmed) |
| 0x98 | 2 × 4 | Up to four player UIDs for the load screen faces, Mark first (confirmed) |

## The game's data (0xC0)

Like IE2, the first sections are direct copies of RAM (`0x020CACEC` -> `0xC0`, delta `0x020CAC2C` on `YEEF`; BSS sits
`0x560` bytes lower on `YEEP` and `0x200` bytes lower on `YEEI`, while all save file offsets stay identical).

### Inventory (confirmed)

| Offset | Size | Field |
|---|---|---|
| 0xC0 | 1 × 1 024 | Count of each item (`0xC0 + id` is item `id` of `data_iz/logic/<lang>/item.dat`, `0..99`) |

Item kinds (`item.dat + 0x21`) match IE2: drinks, food, meals, equipment, formations, tactics and technique manuals.
Story items (`kind = 11`, `"story"`), key items (`kind = 12`, `"key"`), and the three reserved entries (`kind = 0`:
ids `0`, `512`, `513`) are locked by `tools/ie1_save.py` when `--game` is provided.

### Money, friendship, play time, settings

| Offset | Size | Field |
|---|---|---|
| 0x4C0 | 16? | Player name (Shift-JIS), copied to `0x5C` (confirmed) |
| 0x4D4 | 4 | Money / prestige ("Motivation" in French), clamped to `0..999 999` (`0x000F423F`), mirrored at `0x58` (confirmed) |
| 0x4D8 | 4 | Friendship points ("Amitié" in French), clamped to `0..999 999` (`0x000F423F`) (confirmed) |
| 0x4DC | 4 | Play time in frames (1/60 s), mirrored at `0x50` (confirmed) |
| 0x4E4 | 4 | Copied to summary `0x88` ? |
| 0x4EC | 1 | Area, mirrored at `0x85` (confirmed) |
| 0x50A | 1 | Chapter, mirrored at `0x54` (confirmed) |
| 0x9CA | 1 | System › Sound output: `0` = speakers, `1` = headphones (confirmed) |
| 0x9CB | 1 | System › B button: `0` = hold B to run, `1` = hold B to walk (confirmed) |

### Players (0x124C)

**100 records** of **`0x70` bytes** (`0x124C..0x3E0B`, total `0x2BC0` bytes, ending right before the team record at
`0x3E0C`). This differs from IE2, which places 103 records at `0x12A8`. A slot is empty when its UID (`+0x04`) is `0`.
Each record's internal layout is identical to IE2:

| Offset | Size | Field |
|---|---|---|
| +0x00 | 4 | Experience (`u32`) (confirmed) |
| +0x04 | 2 | Player UID (`unitno.dat`; `0` = empty slot; Mark Evans = `1`) (confirmed) |
| +0x0A | 1 | Matches played (guessed, matches IE2) |
| +0x0E | 2 | `403` (`0x0193`) on Mark Evans ? |
| +0x10 | 2 | `151` (`0x0097`, "Crampons Raimon": boots?) ? |
| +0x34 | 2 | Current FP (`u16`; `37` for Mark Lv 1) (confirmed) |
| +0x36 | 2 | Current TP (`u16`; `41` for Mark Lv 1) (confirmed) |
| +0x38 | 2 × 6 | Special techniques (`command.dat` IDs, `0` = empty; 6 slots) (confirmed) |
| +0x4A | 1 | Level (`1..99`) (confirmed) |

**Levels (confirmed).** Identical to IE2: a player's level follows his experience in `data_iz/logic/lvup_exp.dat`
(6 272 bytes = 16 curves of 98 `u32` thresholds for levels 2 to 99; curves 1 to 7 hold player curves, curve 0 is
another table), indexed by `unitbase.dat + 0x40` (values 1 to 6 across all 2 400 players; `lvup_exp.dat`,
`unitno.dat` and curve indices are byte-for-byte identical across `YEEF`, `YEEP`, `YEEI` and `YEES`). On `set`,
`tools/ie1_save.py` writes the level's first XP (`0` for level 1, `curve[level - 2]` for `2..99`) and the level byte,
then recomputes summary `0x55` from the active lineup (`0x3E4C`).

### The team (0x3E0C)

Starts immediately after the 100 player records (`0x3E0C`; IE2 starts at `0x3FB8`). The first `0x40` bytes match a
`team.pkb` header (`+0x00` team name 32 B, `+0x20` team number, `+0x22` formation, `+0x2E` captain UID, `+0x30`
equipment `[boots, boots, gloves]`), followed by:

| Offset | Size | Field |
|---|---|---|
| 0x3E0C | 32 | Team name (`"Raimon"`), copied to summary `0x74` (confirmed) |
| 0x3E4C | 2 × 16 | Active team lineup: 16 player UIDs (`0` = empty); count at `0x56`, mean level at `0x55` (confirmed) |
| 0x3E6C | 2 × 16 | Second 16-UID list (wireless / reserve team?) (guessed) |
| 0x3E8C | 2 × 8 | Extra team metadata (16 bytes) ? |

### Place and objective (0x4F24)

Shifted by `-0x20C` compared to IE2 (`0x5130` -> `0x4F24`):

| Offset | Size | Field |
|---|---|---|
| 0x4F24 | 16 | Place label (`"mr01b04_mn"`) (confirmed) |
| 0x4F64 | 32 | Place name, game letters (`"Foyer sportif"`) (confirmed) |
| 0x4F96 | 16 | `"Objectif"` (confirmed) |
| 0x4FA6 | 64 | Current objective, game letters (`"Aller s'entraîner sur le terrain!"`) (confirmed) |
| 0x5044 | 16 | Current map (`"mr01b04"`) (confirmed) |
| 0x5064 | 16 | Previous map (`"mr01i11"`) (confirmed) |

## Differences from IE2

| Field | IE1 (`INAZUMA_11_EU`) | IE2 (`INAZUMA2_12_EU`) |
|---|---|---|
| Header magic (`0x04`) | `INAZUMA_11_EU` (`YEEF`, `YEEP`, `YEEI`, `YEES`) | `INAZUMA2_12_EU` (`BEEF`, `BEBF`, `BEEP`, `BEBP`, `BEEI`, `BEBI`, `BEES`, `BEBS`) |
| `data_size` (`0x4C`) / `data_end` | `0x7DC4` / `0x7E04` (body `0x7D44` B) | `0x7F0C` / `0x7F4C` (body `0x7E8C` B) |
| Extra block size (`0x90`) / CRC (`0x8C`) | `0x5210` at `0x7E04` | `0x53A0` |
| Inventory (`0xC0`), Money (`0x4D4`/`0x58`), Friendship (`0x4D8`) | Same | Same |
| System settings (`0x9CA` sound, `0x9CB` B button) | Confirmed (`0` or `1`) | Not mapped |
| Player records | `0x124C`, stride `0x70`, **100 slots** (`0x2BC0` B) | `0x12A8`, stride `0x70`, **103 slots** (`0x2D10` B) |
| Player record internals (`+0x00`..`+0x4A`) | Same | Same |
| Team record / active lineup (16 × `u16`) | `0x3E0C` / `0x3E4C` | `0x3FB8` / `0x3FF8` |
| Place / objective / map strings | `0x4F24`..`0x5073` | `0x5130`..`0x527F` |

The full table, with where each part lives in memory: `runtime/game/layout/ie1.tsv` ([`SAVE-FILES.md`](SAVE-FILES.md)).

## Not decoded yet

- Scouting / recruitment state and story/chest bitfields (`0x510..0x9C9` and `0x9D0..0x124B`).
- Per-player training stat bonuses and equipped items beyond the team defaults.
- Contents of the optional `0x5210`-byte extra block (`0x7E04..0xD013`).
- Japanese IE1 (`YEEJ`) per-slot body fields beyond the three `0x5540`-byte header/summary blocks (`0x0040`, `0x5580`, `0xAAC0`) read by `runtime/src/savedata.cpp`.
