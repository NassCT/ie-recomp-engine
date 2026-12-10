# IE2 overlays

Every ARM9 overlay of Inazuma Eleven 2 (French dump), what loads it in the game, and whether our
runs have loaded it. Survey of 2026-12-09, on `ie2-dev`. IE1 has its own table in [`OVERLAYS-IE1.md`](OVERLAYS-IE1.md).

## How overlays are loaded

- The ROM header (offset 0x50) lists 98 overlays, 0 to 97. Overlays 6 to 13 are 32-byte empty stubs.
- `FS_StartOverlay` (0x0200CD9C) goes through `hle_fs_start_overlay`. The log line
  `[ovl] overlay N active` (`dispatch.cpp`) says an overlay was loaded. `[ovl] overlay N was not
  recompiled` would mean the recompiler missed one. No run shows it.
- Boot loads 15 and 94. Then the main overlay area (0x020FCE40) holds 4 (logos), 3 (title and
  menus), 0 (field) or 1 (match). 95 (Mobiclip) plays movies. 97 replaces 94 during a scene
  change and 94 comes back after it.
- Menus are scenes on a stack: the scene manager at 0x0219B920, with lane 0 for the bottom screen
  and lane 1 for the top screen. Push is `0x0203E194(S, lane, scene)`, pop `0x0203E1D0`, set
  `0x0203E150`. The layout is +0x08/+0x0C op per lane (1 push, 2 pop, 0 set), +0x18/+0x1C depth
  per lane, and entry(d, lane) = S + 0x20 + d*24 + lane*12 with the target scene at +8.
  Scene ids come from the scripts. There are no constants in the code for them.
- Tables of `{scene, 0, flag, overlay}` records map a scene to its overlays. ov000 has one for the
  field, ov001 for the match and ov003 for the title and multiplayer menus. Most menus have a
  bottom overlay (lane 0) and a top one (lane 1). Without its own top overlay a menu uses 86
  (generic status).

## Method

- "earlier runs": an `[ovl] overlay N active` line from the IE2 FR dump (boot `ARM9
  02000000..0207A6A0`) in one of the 627 IE2 logs in the build and scratch folders.
- "menus, this survey": reached by hand with `tools/bot/drive.py` from a save.
- "forced scene": the scene was pushed on the stack with `poke` from a field save, then 300
  frames were played. This checks that the overlay loads and runs without context. Script context
  is missing, so a black or half-filled screen there is not an engine bug by itself.
- No run of this survey logged `unhandled` or `not recompiled`.

## Table

Scene numbers are the scene manager's. (match) means the match table in ov001.

| Ov | Address | Size | Screen | Purpose | Scene | How to reach it | Loaded | Note |
|---:|---|---|---|---|---|---|---|---|
| 0 | 020FCE40 | 0x1d720 | both | Field / story (RPG map, events, scripts) | - | New game or load a save | yes (earlier runs) |  |
| 1 | 020FCE40 | 0x2ef00 | both | Match engine | - | Any match | yes (earlier runs) |  |
| 2 | 020FCE40 | 0xe00 | both | Error screen (`MMError`) | - | Save or wireless error only | no | Needs a save or wireless failure |
| 3 | 020FCE40 | 0x26360 | both | Title, main menu, multiplayer menus, movie viewer (`MovieView`) | 1, 12-37, 117, 120 | Boot, after the logos | yes (earlier runs) |  |
| 4 | 020FCE40 | 0xd60 | both | Boot logos | - | Boot | yes (earlier runs) |  |
| 5 | 020FCE40 | 0x14e0 | both | Ending credits (`SetEndrollBG`) | - | End of the story | yes (earlier runs) |  |
| 6 | 020FCE40 | 0x20 | - | Empty stub (32 bytes) | - | - | never (stub) |  |
| 7 | 020FCE40 | 0x20 | - | Empty stub (32 bytes) | - | - | never (stub) |  |
| 8 | 020FCE40 | 0x20 | - | Empty stub (32 bytes) | - | - | never (stub) |  |
| 9 | 020FCE40 | 0x20 | - | Empty stub (32 bytes) | - | - | never (stub) |  |
| 10 | 020FCE40 | 0x20 | - | Empty stub (32 bytes) | - | - | never (stub) |  |
| 11 | 020FCE40 | 0x20 | - | Empty stub (32 bytes) | - | - | never (stub) |  |
| 12 | 020FCE40 | 0x20 | - | Empty stub (32 bytes) | - | - | never (stub) |  |
| 13 | 020FCE40 | 0x20 | - | Empty stub (32 bytes) | - | - | never (stub) |  |
| 14 | 020FCE40 | 0x29c40 | both | Nintendo WFC / DWC client (`nas.nintendowifi.net`) | - | Multiplayer > Nintendo WFC | yes (menus, this survey) | Loads, then white screen forever (bug 1) |
| 15 | 02131A40 | 0x37780 | both | Base engine (dungeon, treasure, quit menu, unit stats) | - | Boot; resident | yes (earlier runs) |  |
| 16 | 02131A40 | 0x25d80 | both | Nintendo WFC settings utility (NitroWiFi) | - | Nintendo WFC > settings | yes (after the bug 1 fix) |  |
| 17 | 02169240 | 0x1ac0 | bottom | Blog | 99 | Field menu | yes (earlier runs) |  |
| 18 | 02169240 | 0x2940 | bottom | Settings (`MASConfig`) | 106 | Field menu | yes (earlier runs) |  |
| 19 | 02169240 | 0x4d40 | bottom | Transfer / headhunt (`HeadhuntData`) | 137 | Field, transfer desk | yes (earlier runs) |  |
| 20 | 02169240 | 0x3880 | bottom | School / club info (`schinfo`) | 136 | Field | yes (earlier runs) |  |
| 21 | 02169240 | 0x2240 | bottom | Ranking | 122 | Field or title | yes (earlier runs) |  |
| 22 | 02169240 | 0x1e80 | bottom | Music collection | 37 | Title > Galerie > Musique | yes (earlier runs) |  |
| 23 | 02169240 | 0x5980 | bottom | Technique binder (`sp_binder`) | 121 | Field or title | yes (earlier runs) |  |
| 24 | 02169240 | 0xfc0 | bottom | Galerie / extras menu | 36 | Title > Galerie | yes (earlier runs) |  |
| 25 | 02169240 | 0x2ec0 | bottom | Computer team and pitch choice | 120 | Multiplayer > Match > computer team | yes (menus, this survey) |  |
| 26 | 02169240 | 0x4a0 | bottom | Message warning | 35 | Contact Mode > Message | yes (menus, this survey) |  |
| 27 | 02169240 | 0x480 | bottom | Contact Mode warning | 34 | Multiplayer > Contact Mode | yes (menus, this survey) |  |
| 28 | 02169240 | 0x45e0 | bottom | Contact Mode message keyboard (`MMProfd`) | 32 | Contact Mode > Message | yes (menus, this survey) |  |
| 29 | 02169240 | 0x1e80 | bottom | Tutorial (`MASTutorial`) | 116 | Field menu | yes (earlier runs) |  |
| 30 | 02169240 | 0x1fc0 | bottom | Wireless match rules | 119 (match) | Wireless match with a partner | no | Needs a second DS |
| 31 | 02169240 | 0x5c60 | bottom | Wireless match members | 118 (match) | Wireless match with a partner | no | Needs a second DS |
| 32 | 02169240 | 0x62e0 | bottom | Multiplayer team | 115 | Multiplayer > team | yes (forced scene) |  |
| 33 | 02169240 | 0x5f20 | bottom | Squad (solo) | 114 | Field menu | yes (forced scene) |  |
| 34 | 02169240 | 0x8e80 | bottom | Players | 113 | Field menu | yes (earlier runs) |  |
| 35 | 02169240 | 0x40e0 | bottom | Osaka training center | 139, 140 | Field, Osaka | yes (forced scene) | With 76 |
| 36 | 02169240 | 0x6480 | bottom | Relation network (`JinmyakuData`) | 135 | Field | yes (earlier runs) |  |
| 37 | 02169240 | 0x5640 | bottom | Practice and friendly matches | 138 | Field | yes (earlier runs) |  |
| 38 | 02169240 | 0x14a0 | bottom | Match results | 143 | Field | yes (earlier runs) |  |
| 39 | 02169240 | 0x2980 | bottom | Rules | 142 | Field | yes (earlier runs) |  |
| 40 | 02169240 | 0x4d40 | bottom | Scout (`ScoutData`) | 134 | Field | yes (earlier runs) |  |
| 41 | 02169240 | 0x45a0 | bottom | Club info | 133 | Field | yes (earlier runs) |  |
| 42 | 02169240 | 0x81c0 | bottom | Player index (`BinderData`) | 103 | Field menu | yes (earlier runs) |  |
| 43 | 02169240 | 0x4d00 | bottom | Member selection | 112 | Field | yes (forced scene) |  |
| 44 | 02169240 | 0x2d20 | bottom | Emblem choice | 100, 101 | Multiplayer > Nom et écusson | yes (menus, this survey) |  |
| 45 | 02169240 | 0x3a00 | bottom | Name entry (`MMName`) | 95 | New game, multiplayer name | yes (earlier runs) |  |
| 46 | 02169240 | 0x6b20 | bottom | Equipment | 93 | Field menu, match | yes (earlier runs) |  |
| 47 | 02169240 | 0xa9c0 | bottom | Formation | 90 | Field menu, match | yes (earlier runs) |  |
| 48 | 02169240 | 0x22c0 | bottom | World map | 94 | Field | yes (earlier runs) |  |
| 49 | 02169240 | 0x4f00 | bottom | Items | 91 | Field menu, match | yes (earlier runs) |  |
| 50 | 02169240 | 0x4bc0 | bottom | Replace unit | 97 | Field | yes (earlier runs) |  |
| 51 | 02169240 | 0x5300 | bottom | Save (`MMSlot`) | 96, 12, 13, 18, 26, 75 | Field, title, match | yes (earlier runs) |  |
| 52 | 02169240 | 0x76a0 | bottom | Shop (`ShopName`) | 102 | Field | yes (earlier runs) |  |
| 53 | 02169240 | 0x9c80 | bottom | Techniques | 92 | Field menu, match | yes (earlier runs) |  |
| 54 | 02169240 | 0x1ca0 | bottom | Training result (`TokkunData`) | 107 | Field, after training | yes (forced scene) |  |
| 55 | 02169240 | 0x3240 | bottom | Training player choice | 108 | Field, training | yes (forced scene) |  |
| 56 | 02169240 | 0x640 | bottom | Script picture | 111 | Field script | yes (forced scene) | Black screen when forced: script context missing |
| 57 | 02169240 | 0x8c60 | bottom | Uniform | 98, 72 | Field menu, match | yes (earlier runs) |  |
| 58 | 02169240 | 0x58c0 | bottom | Technique learning (waza den) | 109 | Field | yes (forced scene) | Black screen when forced, with 88 |
| 59 | 02169240 | 0x3b40 | bottom | Technique learning player choice | 110 | Field | yes (earlier runs) |  |
| 60 | 02169240 | 0x10a0 | bottom | Team title (`teamtitle`) | 104 | Field, match | yes (earlier runs) |  |
| 61 | 02169240 | 0x68c0 | bottom | Contact Mode menu | 28 | Multiplayer > Contact Mode | yes (menus, this survey) |  |
| 62 | 02169240 | 0x3a40 | bottom | Contact Mode match | 30 | Contact Mode > Match | no | Needs a partner ("Aucun adversaire disponible") |
| 63 | 02169240 | 0x23c0 | bottom | Contact Mode settings | 31 | Contact Mode > Paramètres | yes (menus, this survey) | With 89 |
| 64 | 02169240 | 0x60c0 | bottom | Match: bonus (`clbonus`) | 69 | Match | yes (earlier runs) |  |
| 65 | 02169240 | 0x2b00 | bottom | Match screen | 62 | Match | yes (earlier runs) |  |
| 66 | 02169240 | 0x4680 | bottom | Match screen | 55 | Match | yes (earlier runs) |  |
| 67 | 02169240 | 0x2f80 | bottom | Match screen | 60 | Match | yes (earlier runs) |  |
| 68 | 02169240 | 0x1fe0 | bottom | Match: penalty shoot-out setup | 71 | Match | yes (earlier runs) |  |
| 69 | 02169240 | 0x3220 | bottom | Match intro (`pintro`) | 52 | Match | yes (earlier runs) |  |
| 70 | 02169240 | 0x3060 | bottom | Pitch choice (`fieldinf`) | 117 | Multiplayer > Match | yes (menus, this survey) |  |
| 71 | 02169240 | 0x3300 | bottom | Match screen | 63 | Match | yes (earlier runs) |  |
| 72 | 02169240 | 0x3460 | bottom | Match screen, purpose unknown | 64 | Match flow not reached | no | No strings; likely wireless |
| 73 | 02173C20 | 0x1a20 | top | Blog (`SMBlog`) | 99 | With 17 | yes (earlier runs) |  |
| 74 | 02173C20 | 0x700 | top | Settings | 106 | With 18 | yes (earlier runs) |  |
| 75 | 02173C20 | 0x2ee0 | top | Transfer (`SMStat`) | 137 | With 19 | yes (earlier runs) |  |
| 76 | 02173C20 | 0xfc0 | top | Osaka training center (`SVInabikari`) | 139, 140 | With 35 | yes (forced scene) |  |
| 77 | 02173C20 | 0x1fa0 | top | Relation network (`SMJinmyaku`) | 135 | With 36 | yes (earlier runs) |  |
| 78 | 02173C20 | 0xb20 | top | Music collection (`SMCollection`) | 37 | With 22 | yes (earlier runs) |  |
| 79 | 02173C20 | 0xc60 | top | Technique binder (`SMWazaBinder`) | 121 | With 23 | yes (earlier runs) |  |
| 80 | 02173C20 | 0x8c0 | top | Message keyboard (`MMProfu`) | 32 | With 28 | yes (menus, this survey) |  |
| 81 | 02173C20 | 0x12a0 | top | Practice (`SMPractice`) | 138 | With 37 | yes (earlier runs) |  |
| 82 | 02173C20 | 0x2e60 | top | Scout (`SMStat`) | 134 | With 40 | yes (earlier runs) |  |
| 83 | 02173C20 | 0x720 | top | Tutorial | 116 | With 29 | yes (earlier runs) |  |
| 84 | 02173C20 | 0x4e0 | top | Match top screen, purpose unknown | 105 (match) | Match flow not reached | no | No strings |
| 85 | 02173C20 | 0x21c0 | top | Player index (`SMBinder`) | 103 | With 42 | yes (earlier runs) |  |
| 86 | 02173C20 | 0x4b20 | top | Generic status (`SMStat`) | most menus | Default top screen | yes (earlier runs) |  |
| 87 | 02173C20 | 0x1de0 | top | Shop (`SMShop`) | 102 | With 52 | yes (earlier runs) |  |
| 88 | 02173C20 | 0x1140 | top | Technique learning (`SMWd`) | 109 | With 58 | yes (forced scene) |  |
| 89 | 02173C20 | 0x1de0 | top | Contact Mode settings | 29 | With 63 | yes (menus, this survey) |  |
| 90 | 02173C20 | 0x1160 | top | Match top | 69 | Match | yes (earlier runs) |  |
| 91 | 02173C20 | 0xfa0 | top | Match top | 60 | Match | yes (earlier runs) |  |
| 92 | 02173C20 | 0xee0 | top | Match top: penalty shoot-out | 70 | Match | yes (earlier runs) |  |
| 93 | 02173C20 | 0x1280 | top | Match intro (`pintro`) | 52 | Match | yes (earlier runs) |  |
| 94 | 02178740 | 0xe1a0 | both | Resident helper | - | Boot; swapped with 97 during scene changes | yes (earlier runs) |  |
| 95 | 02178740 | 0xc820 | both | Mobiclip movie player | - | Cutscene movies | yes (earlier runs) |  |
| 96 | 02178740 | 0x4fe0 | both | Nintendo WFC helper | - | Loaded by 14 after it unloads 15/16 | yes (after the bug 1 fix) |  |
| 97 | 02178740 | 0x27a0 | both | Scene transition helper | - | Every scene change, then 94 comes back | yes (earlier runs) |  |

## Counts

| | Overlays |
|---|---:|
| Total | 98 |
| Loaded in earlier runs | 61 |
| Loaded in this survey (11 by the menus, 10 by forced scenes) | 21 |
| Loaded once bug 1 was fixed (16, 96) | 2 |
| Never loaded: wireless with a partner (30, 31, 62) | 3 |
| Never loaded: match screens not reached (72, 84) | 2 |
| Never loaded: error screen only (2) | 1 |
| Unused stubs (6 to 13) | 8 |

## Bugs found

1. **Nintendo WFC white screen (IE2 and IE1), fixed (1.7.c-13).** Multiplayer > Nintendo WFC loads overlay 14, then
   the screen fades to white (MASTER_BRIGHT 0x4010) and stays white. There are no more file
   opens, no PXI messages and no `unhandled` line. Dump at frame 6000: active overlays 14 15 51
   94, the game task in 15, the main thread waiting at 0x020BD3A8. 14 should unload 15/16 and
   load 96. That never happens. The comment in `pxi.cpp` says that WM and DWC fail at once and the
   game takes its error path (overlay 2 or a message). The game instead waits for an answer that
   never comes.
2. **Multiplayer > Échange > Créer freezes, fixed (1.7.c-14).** The "En attente... Veuillez patienter" screen with the
   antenna stops drawing: frames 37 apart are identical, the arrows stop moving, and B and the
   Retour button do nothing. Expected: cancel with B, or an error. Probably the same missing
   WM answer as bug 1.

   Cause of both: the ARM7 services the wireless code waits for were missing. The "main thread
   waiting at 0x020BD3A8" above is the card thread; the WFC code spun on PXI tag 4 (firmware
   flash) being ready, then the settings utility (16) waited for tag 8 (power management), and
   leaving it calls `OS_ResetSystem`. Échange waited for tag 10 (WM). The runtime now answers
   these as a DS alone with no access point (`arm7_wm.cpp`, `arm7_nvram.cpp`, `arm7_pm.cpp`,
   the reset in `pxi.cpp`): Nintendo WFC opens its utility and returns to the title screen,
   downloads end with error 50099 (no access point), Échange waits and B cancels.
3. **Wrong screen name (fixed).** `screen_name()` called overlay 28 "Extras". The Galerie is 24.
   28 is the Contact Mode keyboard. Only the session log was affected.

## Not checked

- 30 and 31 (wireless match), 62 (Contact Mode match) and the Échange host need a second DS.
- 72 (match scene 64) and 84 (match top scene 105) were not reached. Their scenes are in the
  match table only, and a match savestate from `build/checkpoints` did not load in this build.
- 2 needs a save or wireless failure. 5 (credits) loaded in earlier runs.
