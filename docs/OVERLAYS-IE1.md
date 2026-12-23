# IE1 overlays

Every ARM9 overlay of Inazuma Eleven (French dump), what loads it in the game, and whether our
runs have loaded it. Survey of 2026-12-09, on `ie1-dev`. IE2 has its own
table in [`OVERLAYS.md`](OVERLAYS.md).

## How overlays are loaded

- The ROM header (offset 0x50) lists 91 overlays, 0 to 90. Overlays 6 to 13 are 32-byte empty stubs.
- `FS_StartOverlay` goes through `hle_fs_start_overlay`. The log line
  `[ovl] overlay N active` (`dispatch.cpp`) says an overlay was loaded. `[ovl] overlay N was not
  recompiled` would mean the recompiler missed one. No run shows it.
- Boot loads 15 and 87. Then the main overlay area (0x020FCD40) holds 4 (logos), 3 (title and
  menus), 0 (field) or 1 (match). 88 (Mobiclip) plays movies. 90 replaces 87 during a scene
  change and 87 comes back after it.
- Menus are scenes on a stack: the scene manager at 0x02197960, with lane 0 for the bottom screen
  and lane 1 for the top screen. The layout is +0x08/+0x0C op per lane (1 push, 2 pop, 0 set), +0x18/+0x1C depth
  per lane, and entry(d, lane) = S + 0x20 + d*24 + lane*12 with the target scene at +8.
  Scene ids come from the scripts. There are no constants in the code for them.
  Each screen is an object in the heap: word 0 its class (a table of methods in its overlay's .data),
  word 1 the manager; manager +0x80 points to the current bottom-screen object. In a match it is the
  play screen (class 0x02129AF4, ov001): +8 the match state (0 before the kick-off and during the
  placement, 4 play, 0xb duels, 0x3c the names shown before a set piece), +0x20 a byte set once the
  play has started. A set piece waiting for its kick target ("Toucher l'endroit où envoyer le
  ballon !") is state 4 with nothing moving. Match scene 63 is "Sortez votre stylet !" (overlay 66,
  class 0x021691C8). The match bot reads both (`tools/bot/ie1_match.py`, `STYLUS` and `PLAY`).
- Tables of `{scene, 0, flag, overlay}` records map a scene to its overlays. ov000 has one for the
  field, ov001 for the match and ov003 for the title and multiplayer menus. Most menus have a
  bottom overlay (lane 0) and a top one (lane 1). Without its own top overlay a menu uses 79
  (generic status).
- The scene ids are the same as in IE2. IE1 has no ranking, music collection, technique binder,
  Galerie or computer-team screens, so the overlay numbers shift: IE1 0-20 = IE2 0-20, IE1 21-72 =
  IE2 26-77, IE1 73-90 = IE2 80-97. The first column gives the IE2 number in brackets.

## Method

- "earlier runs": an `[ovl] overlay N active` line from the IE1 dump (boot `ARM9
  02000000..02079F14`) in one of the 35 IE1 logs.
- "menus, this survey": reached by hand with `tools/bot/drive.py`.
- "forced scene": the scene was pushed on the stack with `poke` from a savestate on the field
  (chapter 3) or in the multiplayer menu, then 300 frames were played. This checks that the overlay loads and runs without context. Script context
  is missing, so a black or half-filled screen there is not an engine bug by itself.
- No run of this survey logged `unhandled` or `not recompiled`.

## Table

Scene numbers are the scene manager's. (match) means the match table in ov001.

| Ov (IE2) | Address | Size | Screen | Purpose | Scene | How to reach it | Loaded | Note |
|---:|---|---|---|---|---|---|---|---|
| 0 (0) | 020FCD40 | 0x1bee0 | both | Field / story (RPG map, events, scripts) | - | New game or load a save | yes (earlier runs) |  |
| 1 (1) | 020FCD40 | 0x2e200 | both | Match engine | - | Any match | yes (earlier runs) |  |
| 2 (2) | 020FCD40 | 0xe00 | both | Error screen (`MMError`) | - | Save or wireless error only | no | Needs a save or wireless failure |
| 3 (3) | 020FCD40 | 0x22640 | both | Title, main menu, multiplayer menus, movie viewer (`MovieView`) | 1, 12-37, 117, 120 | Boot, after the logos | yes (earlier runs) |  |
| 4 (4) | 020FCD40 | 0xd60 | both | Boot logos | - | Boot | yes (earlier runs) |  |
| 5 (5) | 020FCD40 | 0x14a0 | both | Ending credits (`SetEndrollBG`) | - | End of the story | no | End of the story not reached in our IE1 runs |
| 6 (6) | 020FCD40 | 0x20 | - | Empty stub (32 bytes) | - | - | never (stub) |  |
| 7 (7) | 020FCD40 | 0x20 | - | Empty stub (32 bytes) | - | - | never (stub) |  |
| 8 (8) | 020FCD40 | 0x20 | - | Empty stub (32 bytes) | - | - | never (stub) |  |
| 9 (9) | 020FCD40 | 0x20 | - | Empty stub (32 bytes) | - | - | never (stub) |  |
| 10 (10) | 020FCD40 | 0x20 | - | Empty stub (32 bytes) | - | - | never (stub) |  |
| 11 (11) | 020FCD40 | 0x20 | - | Empty stub (32 bytes) | - | - | never (stub) |  |
| 12 (12) | 020FCD40 | 0x20 | - | Empty stub (32 bytes) | - | - | never (stub) |  |
| 13 (13) | 020FCD40 | 0x20 | - | Empty stub (32 bytes) | - | - | never (stub) |  |
| 14 (14) | 020FCD40 | 0x298e0 | both | Nintendo WFC / DWC client (`nas.nintendowifi.net`) | - | Multiplayer > Nintendo WFC | yes (menus, this survey) | White screen forever before the bug 1 fix |
| 15 (15) | 02130C40 | 0x35660 | both | Base engine (dungeon, treasure, quit menu, unit stats) | - | Boot; resident | yes (earlier runs) |  |
| 16 (16) | 02130C40 | 0x25e40 | both | Nintendo WFC settings utility (NitroWiFi) | - | Nintendo WFC > settings | yes (after the bug 1 fix) |  |
| 17 (17) | 021662C0 | 0x1b20 | bottom | Blog | 99 | Field menu | yes (earlier runs) |  |
| 18 (18) | 021662C0 | 0x14a0 | bottom | Settings (`MASConfig`) | 106 | Field menu | yes (earlier runs) |  |
| 19 (19) | 021662C0 | 0x49a0 | bottom | Transfer / headhunt (`HeadhuntData`) | 137 | Field, transfer desk | yes (forced scene) |  |
| 20 (20) | 021662C0 | 0x2ce0 | bottom | School / club info (`schinfo`) | 136 | Field | yes (forced scene) |  |
| 21 (26) | 021662C0 | 0x4a0 | bottom | Message warning | 35 | Contact Mode > Message | yes (forced scene) |  |
| 22 (27) | 021662C0 | 0x480 | bottom | Contact Mode warning | 34 | Multiplayer > Contact Mode | yes (forced scene) |  |
| 23 (28) | 021662C0 | 0x45e0 | bottom | Contact Mode message keyboard (`MMProfd`) | 32 | Contact Mode > Message | yes (forced scene) |  |
| 24 (29) | 021662C0 | 0x1ea0 | bottom | Tutorial (`MASTutorial`) | 116 | Field menu | yes (forced scene) |  |
| 25 (30) | 021662C0 | 0x1fc0 | bottom | Wireless match rules | 119 (match) | Wireless match with a partner | no | Needs a second DS |
| 26 (31) | 021662C0 | 0x5c60 | bottom | Wireless match members | 118 (match) | Wireless match with a partner | no | Needs a second DS |
| 27 (32) | 021662C0 | 0x6280 | bottom | Multiplayer team | 115 | Multiplayer > team | yes (forced scene) |  |
| 28 (33) | 021662C0 | 0x5f00 | bottom | Squad (solo) | 114 | Field menu | yes (earlier runs) |  |
| 29 (34) | 021662C0 | 0x7900 | bottom | Players | 113 | Field menu | yes (earlier runs) |  |
| 30 (35) | 021662C0 | 0x41c0 | bottom | Osaka training center | 139, 140 | Field, Osaka | yes (forced scene) |  |
| 31 (36) | 021662C0 | 0x6460 | bottom | Relation network (`JinmyakuData`) | 135 | Field | yes (forced scene) |  |
| 32 (37) | 021662C0 | 0x5460 | bottom | Practice and friendly matches | 138 | Field | yes (forced scene) |  |
| 33 (38) | 021662C0 | 0x14a0 | bottom | Match results | 143 | Field | yes (forced scene) |  |
| 34 (39) | 021662C0 | 0x1e40 | bottom | Rules | 142 | Field | yes (forced scene) |  |
| 35 (40) | 021662C0 | 0x4ae0 | bottom | Scout (`ScoutData`) | 134 | Field | yes (forced scene) |  |
| 36 (41) | 021662C0 | 0x4600 | bottom | Club info | 133 | Field | yes (forced scene) |  |
| 37 (42) | 021662C0 | 0x6640 | bottom | Player index (`BinderData`) | 103 | Field menu | yes (forced scene) |  |
| 38 (43) | 021662C0 | 0x4d00 | bottom | Member selection | 112 | Field | yes (forced scene) |  |
| 39 (44) | 021662C0 | 0x2d20 | bottom | Emblem choice | 100, 101 | Multiplayer > Nom et écusson | yes (earlier runs) |  |
| 40 (45) | 021662C0 | 0x3a00 | bottom | Name entry (`MMName`) | 95 | New game, multiplayer name | yes (earlier runs) |  |
| 41 (46) | 021662C0 | 0x6780 | bottom | Equipment | 93 | Field menu, match | yes (forced scene) |  |
| 42 (47) | 021662C0 | 0xa200 | bottom | Formation | 90 | Field menu, match | yes (earlier runs) |  |
| 43 (48) | 021662C0 | 0x19c0 | bottom | World map | 94 | Field | yes (earlier runs) |  |
| 44 (49) | 021662C0 | 0x4dc0 | bottom | Items | 91 | Field menu, match | yes (earlier runs) |  |
| 45 (50) | 021662C0 | 0x4980 | bottom | Replace unit | 97 | Field | yes (earlier runs) |  |
| 46 (51) | 021662C0 | 0x5300 | bottom | Save (`MMSlot`) | 96, 12, 13, 18, 26, 75 | Field, title, match | yes (earlier runs) |  |
| 47 (52) | 021662C0 | 0x4ce0 | bottom | Shop (`ShopName`) | 102 | Field | yes (earlier runs) |  |
| 48 (53) | 021662C0 | 0x9520 | bottom | Techniques | 92 | Field menu, match | yes (forced scene) |  |
| 49 (54) | 021662C0 | 0x19a0 | bottom | Training result (`TokkunData`) | 107 | Field, after training | yes (forced scene) |  |
| 50 (55) | 021662C0 | 0x3220 | bottom | Training player choice | 108 | Field, training | yes (forced scene) |  |
| 51 (56) | 021662C0 | 0x640 | bottom | Script picture | 111 | Field script | yes (forced scene) | Black screen when forced: script context missing |
| 52 (57) | 021662C0 | 0x8c20 | bottom | Uniform | 98, 72 | Field menu, match | yes (forced scene) |  |
| 53 (58) | 021662C0 | 0x58a0 | bottom | Technique learning (waza den) | 109 | Field | yes (forced scene) | Black screen when forced, with 81 |
| 54 (59) | 021662C0 | 0x3940 | bottom | Technique learning player choice | 110 | Field | yes (forced scene) |  |
| 55 (60) | 021662C0 | 0x10a0 | bottom | Team title (`teamtitle`) | 104 | Field, match | yes (forced scene) |  |
| 56 (61) | 021662C0 | 0x59e0 | bottom | Contact Mode menu | 28 | Multiplayer > Contact Mode | yes (forced scene) |  |
| 57 (62) | 021662C0 | 0x2cc0 | bottom | Contact Mode match | 30 | Contact Mode > Match | yes (forced scene) |  |
| 58 (63) | 021662C0 | 0x1c60 | bottom | Contact Mode settings | 31 | Contact Mode > Paramètres | yes (forced scene) |  |
| 59 (64) | 021662C0 | 0x5f60 | bottom | Match: bonus (`clbonus`) | 69 | Match | yes (earlier runs) |  |
| 60 (65) | 021662C0 | 0x2ac0 | bottom | Match screen | 62 | Match | yes (earlier runs) |  |
| 61 (66) | 021662C0 | 0x4420 | bottom | Match screen | 55 | Match | yes (earlier runs) |  |
| 62 (67) | 021662C0 | 0x2f00 | bottom | Match screen | 60 | Match | yes (earlier runs) |  |
| 63 (68) | 021662C0 | 0x1fe0 | bottom | Match: penalty shoot-out setup | 71 | Match | no | Match flow not reached in our IE1 runs |
| 64 (69) | 021662C0 | 0x3220 | bottom | Match intro (`pintro`) | 52 | Match | yes (earlier runs) |  |
| 65 (70) | 021662C0 | 0x2880 | bottom | Pitch choice (`fieldinf`) | 117 | Multiplayer > Match | yes (forced scene) |  |
| 66 (71) | 021662C0 | 0x30c0 | bottom | Match screen | 63 | Match | yes (earlier runs) |  |
| 67 (72) | 021662C0 | 0x32e0 | bottom | Match screen, purpose unknown | 64 | Match flow not reached | no | Match flow not reached in our IE1 runs |
| 68 (73) | 02170500 | 0x1a60 | top | Blog (`SMBlog`) | 99 | With 17 | yes (earlier runs) |  |
| 69 (74) | 02170500 | 0x780 | top | Settings | 106 | With 18 | yes (earlier runs) |  |
| 70 (75) | 02170500 | 0x2f20 | top | Transfer (`SMStat`) | 137 | With 19 | yes (forced scene) |  |
| 71 (76) | 02170500 | 0xfc0 | top | Osaka training center (`SVInabikari`) | 139, 140 | With 30 | yes (forced scene) |  |
| 72 (77) | 02170500 | 0x1f80 | top | Relation network (`SMJinmyaku`) | 135 | With 31 | yes (forced scene) |  |
| 73 (80) | 02170500 | 0x8a0 | top | Message keyboard (`MMProfu`) | 32 | With 23 | yes (forced scene) |  |
| 74 (81) | 02170500 | 0x12a0 | top | Practice (`SMPractice`) | 138 | With 32 | yes (forced scene) |  |
| 75 (82) | 02170500 | 0x2ea0 | top | Scout (`SMStat`) | 134 | With 35 | yes (forced scene) |  |
| 76 (83) | 02170500 | 0x780 | top | Tutorial | 116 | With 24 | yes (forced scene) |  |
| 77 (84) | 02170500 | 0x4e0 | top | Match top screen, purpose unknown | 105 (match) | Match flow not reached | no | Match flow not reached in our IE1 runs |
| 78 (85) | 02170500 | 0x1c40 | top | Player index (`SMBinder`) | 103 | With 37 | yes (forced scene) |  |
| 79 (86) | 02170500 | 0x42a0 | top | Generic status (`SMStat`) | most menus | Default top screen | yes (earlier runs) |  |
| 80 (87) | 02170500 | 0x1aa0 | top | Shop (`SMShop`) | 102 | With 47 | yes (earlier runs) |  |
| 81 (88) | 02170500 | 0x1100 | top | Technique learning (`SMWd`) | 109 | With 53 | yes (forced scene) |  |
| 82 (89) | 02170500 | 0x1c40 | top | Contact Mode settings | 29 | With 58 | yes (forced scene) |  |
| 83 (90) | 02170500 | 0xf40 | top | Match top | 69 | Match | yes (earlier runs) |  |
| 84 (91) | 02170500 | 0xfa0 | top | Match top | 60 | Match | yes (earlier runs) |  |
| 85 (92) | 02170500 | 0xee0 | top | Match top: penalty shoot-out | 70 | Match | no | Match flow not reached in our IE1 runs |
| 86 (93) | 02170500 | 0x1280 | top | Match intro (`pintro`) | 52 | Match | yes (earlier runs) |  |
| 87 (94) | 021747A0 | 0xe1c0 | both | Resident helper | - | Boot; swapped with 97 during scene changes | yes (earlier runs) |  |
| 88 (95) | 021747A0 | 0xc820 | both | Mobiclip movie player | - | Cutscene movies | yes (earlier runs) |  |
| 89 (96) | 021747A0 | 0x4fe0 | both | Nintendo WFC helper | - | Loaded by 14 after it unloads 15/16 | yes (after the bug 1 fix) |  |
| 90 (97) | 021747A0 | 0x1be0 | both | Scene transition helper | - | Every scene change, then 94 comes back | yes (earlier runs) |  |

## Counts

| | Overlays |
|---|---:|
| Total | 91 |
| Loaded in earlier runs | 33 |
| Loaded in this survey (14 by Nintendo WFC, the rest by forced scenes) | 40 |
| Loaded once bug 1 was fixed (16, 89) | 2 |
| Never loaded: wireless match with a partner (25, 26) | 2 |
| Never loaded: match screens not reached (63, 67, 77, 85) | 4 |
| Never loaded: ending credits (5) and error screen (2) | 2 |
| Unused stubs (6 to 13) | 8 |

## Bugs found

1. **Nintendo WFC white screen, fixed (1.7.c-13).** Same as IE2: Multiplayer > Nintendo WFC loads
   overlay 14, then the screen stays white with no file opens, no PXI messages and no `unhandled`
   line. Overlay 89 (WFC helper) is never loaded. Cause: the WFC code waited for ARM7 services the
   runtime lacked (firmware flash on PXI tag 4, power management on tag 8, the reset of
   `OS_ResetSystem`; the local wireless menus wait for WM on tag 10). With them, Nintendo WFC opens
   its settings utility (16) and B returns to the title screen; downloads end with error 50099.
2. **Wrong screen name (fixed).** `NTR_SCREEN_NAMES` in `game_ie2fr.h` named overlay 28 "Extras".
   That is IE2's Galerie, overlay 24.

Forced scenes 109 (53 + 81) and 111 (51) give a black screen, as in IE2: the script context is
missing. Scenes 143, 102, 136 and 137 show Japanese placeholder text when forced, for the same
reason. Neither is taken as an engine bug.

## Not checked

- 25 and 26 (wireless match) need a second DS.
- 63 (penalty setup, match scene 71), 85 (penalty top, match scene 70), 67 (match scene 64) and
  77 (match scene 105) were not reached in our IE1 matches.
- 5 needs the end of the story; 2 needs a save or wireless failure.

## The other cartridges

The table is the French cartridge's (`YEEF`, `config/ie1`). The English (`YEEP`, `config/ie1en`), Italian
(`YEEI`, `config/ie1it`) and Spanish (`YEES`, `config/ie1es`) cartridges are the same build with the same 91 overlays
and the same functions; only the addresses after the language function (0x0209d648, 4 bytes longer on `YEEP`) move:

| | `YEEF` | `YEEP` | `YEEI` | `YEES` |
|---|---|---|---|---|
| Main ARM9, decompressed | 0xc2a38 | 0xc24d8 | 0xc2838 | 0xc2918 |
| Data, BSS and overlay bases | - | −0x560 | −0x200 | −0x120 |
| Main overlay area | 0x020FCD40 | 0x020FC7E0 | 0x020FCB40 | 0x020FCC20 |
| Mobiclip decoder (overlay 88) | 0x0217A534 | 0x02179FD4 | 0x0217A334 | 0x0217A414 |
| Match players (bot) | 0x0225E860 | 0x0225E300 | 0x0225E660 | 0x0225E740 |

Overlay numbers, sizes and what loads them are the same. In the `dsd/` of `YEEI`, `ov059` has two more tiny functions and
ds-decomp places four stubs of the secure area elsewhere; the game plays the same.

## The Japanese cartridge (`YEEJ`, Preview)

`Inazuma Eleven (Japan)` (`YEEJ`, maker `HF`, SHA-1 `e74f1ccb2e948dea1f094a89df6247ce4fd631da`, `config/ie1jp`) is an
earlier 2008 build, not a translation of the European one: NitroSDK 4.2 (Europe: 5.4), a main ARM9 of `0xb8718` bytes,
68 overlays (Europe: 91), the main overlay area at `0x020FE6C0`, no DS Protect overlay, no cooperative `Task_*`
scheduler, pure Shift-JIS text (1,759 files, no language folders), and the Mobiclip decoder embedded directly in main
ARM9 (`0x0209F580`–`0x020A6058`, 6 entries in `config/ie1jp/code_blobs.tsv`).

`config/ie1jp` and `runtime/src/game_ie1jp.h` now implement this build (11,475 recompiled functions, 0 unhandled, 160
verified names in `names.tsv`, 44 HLE hooks in `hle.tsv`, NitroSDK 4.2 IRQ/thread/card pool definitions, Japanese
3-slot `INAZUMA_ELEVEN\0` save reading at `0x0040`/`0x5580`/`0xAAC0` in `runtime/src/savedata.cpp`,
`config/ie1jp/achievements/achievements.json`, Discord Rich Presence with live match scores, and `Sprite3D_IsOnScreen`
widescreen culling). Because the 2008 build lacks the draggable bag icon backported from IE2 to European IE1,
`NTR_WIDE_TOUCH_*` and `NTR_WIDE_BAG_*` stay intentionally undefined.

Live-verified on compiled `ie1jp` (`ie1jp.pak`) through the Mobiclip intro video (`overlay 4`), title screen
(`overlay 3`), hiragana name entry, opening cutscene, chapter 1 field (`overlay 0`), exploration, in-game menu,
save/reload (`YEEJ` + `first_save` achievement), widescreen `16:10`/`16:9` and pause menu in all 6 languages. It remains
tagged **Preview** (`Q2=B`) until a full playthrough and owner test confirm end-to-end story completion.

Its overlays against the French cartridge's, for the screens the engine knows: name keyboard 40 → 29, time-out 60 → 46,
placement 61 → 47, statistics 62 → 48, shoot-out order 63 → 49, teams 64 → 50, stylus screen 66 → 51; 87 is part of
ov001. The scene manager is reached through `0x020FB630`, its `+0x80` is the bottom screen's object. In the field the
leader's place is `0x021642B0` (the other characters every 0xD0 bytes) and the map's name `0x020D07C0`
(`tools/bot/world.py`, `goto` and `talk`). The script strings have a header of 4 bytes instead of 8 (`tools/ie_world.py`).
