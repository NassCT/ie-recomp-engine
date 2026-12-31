# IE2 online hooks (private test, roadmap 5.2)

Status: **engine side done for the European cartridges** (Firestorm `BEEF`, `BEEP`, `BEEI`, `BEES`; Blizzard `BEBF`, `BEBP`, `BEBI`,
`BEBS`), behind `NTR_ONLINE_IE2=1`, development only. The server takes them behind `ONLINE_IE2_ENABLED`. Without the flag nothing
changes: an IE2 cartridge is refused by the online layer exactly as before.

IE2 runs on IE1's engine. Everything the IE1 online layer does ([`IE1-HOOKS.md`](IE1-HOOKS.md),
[`IE1-REMOTE-PLAYERS.md`](IE1-REMOTE-PLAYERS.md), [`IE1-ONLINE-BOOT.md`](IE1-ONLINE-BOOT.md),
[`IE1-ONLINE-SAVE.md`](IE1-ONLINE-SAVE.md)) works on IE2 with IE2's address table: the overworld reader
(map, position, facing, walk/run, busy), the movement publisher, the remote players drawn as the game's own
billboard in the 3D frame, the boot straight into the world, the START filter, the save signal, the fair play
rules and the online menu; since roadmap 5.8 also the automatic save and the player looks and avatars
(section 6).

- Header: [`runtime/include/ntr/ie2_online_hooks.h`](../../runtime/include/ntr/ie2_online_hooks.h)
- Code: [`runtime/src/ie2_online_hooks.cpp`](../../runtime/src/ie2_online_hooks.cpp)
- Tests: [`tools/tests/test_ie2_online_hooks.py`](../../tools/tests/test_ie2_online_hooks.py),
  [`tools/tests/cpp/ie2_online_hooks_test.cpp`](../../tools/tests/cpp/ie2_online_hooks_test.cpp)

## 1. What is game-agnostic now

- `is_online_cartridge(code, out)`: a European IE1 cartridge, or an IE2 one (its code, or `ie2fr`, `ie2en`, `ie2it`, `ie2es`) when
  `NTR_ONLINE_IE2=1` (exactly `1`, read once, only looked at for an IE2 code). Used by
  `OnlineSessionController::start` / `start_from_env`, `host_boot_reset_parameter` and the ghost test.
- `online_overworld_addresses(cart)` / `online_boot_addresses(cart)`: IE1's or IE2's table.
- `online_game_of(cart)` (1 or 2): remote players of another game are never drawn, even on the same map ID
  (both games hash map names of the same form, `mr12b03`, into the same ID space).
- `Ie1OverworldAddresses` carries the CharacterManager header offsets (`char_mgr_party_handles_offset`,
  `char_mgr_party_count_offset`, `char_mgr_entities_offset`) and a second field scene ID
  (`field_alt_scene_id`); IE1's defaults keep IE1's behaviour.
- `Cartridge` (`online_bridge.h`) has `Ie2FrFire` (`BEEF`) and `Ie2FrBlizzard` (`BEBF`), language `fr`; the
  protocol parser accepts these two codes (the server never sends them today).
- `select_ie1_leader_billboard` picks the leader among characters standing on the same spot: IE2 stacks the
  three followers on the leader when a map opens, so four characters (8 quads) stood on the feet and the
  leader was not found. The quads of one character share a polygon ID; the leader is the ID whose depth is
  nearest the projected feet (live: leader ID 9 at depth 116 740 for feet at 116 732, followers 116 816 to
  116 930). With one character on the feet, the result is IE1's as before.

## 2. IE2 address table (`BEEF` = `BEBF`)

Tempête de Feu and Tempête de Glace are one executable (`config/ie2fr/code_variants.tsv`: only BIOS call stubs
differ), so one table serves both. Each address was found by matching IE1's function in IE2's ARM9 binary
(the instruction words compared with relocations masked, from the `dsd` symbols and relocations of
`config/ie1` and `config/ie2fr`) and reading the IE2 function's literal pool:

| Field | IE1 FR (`YEEF`) | IE2 FR | How |
|---|---:|---:|---|
| `char_mgr_ptr_addr` | `0x020C4C2C` | `0x020C4614` | the literal in the 8 matching users of IE1's 25 |
| CharacterManager handles / count / entities | `+0x18` / `+0x28` / `+0x30` | **`+0x28` / `+0x38` / `+0x40`** | `GetEntity` `0x020883A4`, `GetSlot` `0x02087AE8` (IE1 `0x02085BB4`, `0x0208530C`) |
| FieldEntity (handle `+0x5C`, anim `+0x60`, facing `+0x64`, yaw `+0x6A`, pos `+0x84`, speed `+0xA0`), stride `0xD4`, 24 slots | | the same | `Spawn` `0x020881A4` (IE1 `0x020859C0`), live |
| EventScriptManager | `0x020D9ED8` | `0x020D97B8` | literal votes |
| `event_running` / `event_state` | `+0x6A64` / `+0x6A78` | **`+0x6A88` / `+0x6A9C`** | `IsRunning` `0x02052798` (IE1 `0x020525D4`) |
| `g_app` (`scene_mgr_ptr` = `+0x30`) | `0x020C4B00` | `0x020C44C0` | the setter `0x0203E400`, the start `0x0203EC9C` |
| title flags / cursor | `0x020C5014` `+0xC0` | `0x020C4A14` **`+0xC2`** | the start writes `1` at `+0xC0` and `6` at `+0xC2` for the reset parameter `0x15`/`0x16` |
| `NNS_G3dGlb` | `0x020BF978` | `0x020BF338` | `NNS_G3dWorldPosToScrPos` `0x0202BC70`, viewport getter `0x02028A0C` |
| map name | `0x020D4808` | `0x020D44B8` | `NTR_PLACE_MAP` of `game_ie2fr.h` (FieldPlace `0x020D3B60` + `0x958`) |
| overlays: story / title / video | `0` / `3` / `88` | `0` / `3` / `95` | `game_ie2fr.h` (`0x020FCE40`, `0x02178740`) |
| field scene at SceneManager `+0x30` | `0x83` | `0x83`, also **`0x82`** | live: after some loads `0x82` (the field's other scene, registered by ov000 `0x020FCF44`) stays there while the player walks freely; the X menu is `0x8D` |

The title scenes (`0x0A` menu, `0x0D` files), the modes (`1` title, `3` story, `4` startup), and the reset
parameter `0x15` are IE1's; the direct start's addresses are in `IE1-ONLINE-BOOT.md`, section 2. The IE2 save mirror (area byte, chapter, player name) is
not mapped: the map comes from its name only.

The tables are the French ones. In the other languages the data, the BSS and every overlay sit lower by one constant
(`ie2_bss_shift`: English `0x620`, Italian `0x3C0`, Spanish `0x1E0`), and the code below `0x020A0604` stays. One exception:
the direct start's `text_fn` (`0x020A0854`) is at `0x020A0858` in English. `test_versus_addresses.py` finds each address again
with `tools/port_addresses.py`.

## 3. Verified live (BEEF, headless, Ehime west street save, screenshots kept outside the repository)

- `NTR_ONLINE_IE2=1 NTR_ONLINE_BOOT_TEST=1`: straight into the world, no title nor file screen (frame 63 on
  the « allez à Kyoto » save), as on IE1.
- Overworld reader: map `mr12b03`, leader in slot 0 (handle `0x100`), three followers; walking east moves `x`
  from `0x5330` to `0x6950` with anim `0xC351` and speed `0x140`; facing 2 then 4 after turning south.
- Busy: the X menu (scene `0x8D`) and a dialogue with an NPC (`event_running` 1, `event_state` 2).
- `NTR_ONLINE_GHOST_TEST=1`: a ghost with the leader's sprite walks its circle around the leader, its own facing
  and walk cycle, hidden behind the shop walls and the followers in front of it.
- START on the free overworld: in Solo it opens the same « Quitter ? … retourner à l'écran titre ? » box as IE1;
  with the filter on it does nothing.
- Tempête de Glace (`BEBF`, `PAK=…ie2blizzard.pak`): the same start into the world (frame 118); the ghost was not checked by eye there.
- Without `NTR_ONLINE_IE2`: no `[online]` line, the game starts on its logos (mode 4) as before, even with
  `NTR_ONLINE_BOOT_TEST=1 NTR_ONLINE_GHOST_TEST=1`.

- The other languages, on a local server (31 December): English in the world headless, and whole matches with the shoot-out
  between languages ([`VERSUS.md`](VERSUS.md), section 6). A game older than them ignores a player on these cartridges.

Not checked yet: a first online start without a save (name entry), a remote player from a real server, a match.
The automatic save and the looks are checked in section 6.

## 4. Test it

```sh
python3 tools/bot/drive.py serve build/cmake-rel-ie2fr/game/ie2 ~/work ~/work/start.sav \
  NTR_ONLINE_IE2=1 NTR_ONLINE_BOOT_TEST=1 NTR_ONLINE_GHOST_TEST=1
python3 -m unittest tools/tests/test_ie2_online_hooks.py
```

## 5. What the server had to add (`NassCT/ie-recomp-server`; done, for the four languages)

1. `ie-protocol`: `Cartridge::Ie2FrFire` = `"BEEF"`, `Ie2FrBlizzard` = `"BEBF"` (later `BEEP`/`BEBP`,
   `BEEI`/`BEBI`, `BEES`/`BEBS`), with a `game()` (1 or 2) next to `ALL`.
2. Database: the `online.characters` cartridge check (`online_characters_cartridge_chk`, last set by
   `20261217000007_spanish_ie1_cartridge.sql`) extended by a new append-only migration; a character keeps
   its game (no move between IE1 and IE2).
3. Character creation and tickets: accept the IE2 codes behind a server setting (private test first), refuse
   the Japanese builds as today.
4. World: rooms keyed by `(game, map_id, channel_id)` instead of `(map_id, channel_id)` (`online/world.rs`),
   since IE1 and IE2 map IDs overlap; `Local` chat, presence, parties and friends' « here, on your map » follow
   the same key. Feu and Glace share one world (same maps).
5. Online saves (`online/save.rs`): the save check accepts IE2 saves for an IE2 character (the cloud save code
   already reads `BEES/BEBS/BEEI/BEBI`); a Feu save may go on a Glace session and back (the launcher warns,
   never blocks).
6. Looks: an `IE2_LOOKS` list of IE2 character IDs (`[1]`, Mark, for now), checked at character creation
   and in the look change instead of `IE1_LOOKS` for an IE2 character. The engine draws any character ID the
   cartridge has (section 6.2), so the list only grows on the server. IE2's IDs of the main characters are
   IE1's (1 Mark, 2 Nathan, 10 Axel, 13 Nelly, 30 Jude, checked in IE2's `unitbase.dat`); IE2's new characters
   have their own IDs, to read in `unitbase.dat` (`tools/ie2_data.py export`) before adding them. Avatars:
   `Ie1Avatar::validate` holds for IE2 too (the same ranges: 640 heads, 1931 head palettes, 484 outfits,
   palettes up to 9000 on `BEEF`, the same counts as `YEEF`); the server may keep avatars IE1-only until the
   launcher's preview reads IE2's files.
7. Matches (lockstep, `ram_checkpoint`): IE2's match addresses differ; keep PvP IE1-only until the IE2 match
   hooks exist.
8. Engine: on IE2 the automatic save and the looks and avatars work as on IE1 (section 6). The online save
   upload is the same file and the same signal (`reason` `autosave`), so the server needs nothing more for it
   than item 5. The bridge speaks protocol 2, which the server asks for IE2.
9. Launcher: the multiplayer mode lists IE2 cartridges only when the server says so, and passes
   `NTR_ONLINE_IE2=1` to the game while the engine keeps it behind the flag.

## 6. Automatic save, looks and avatars (roadmap 5.8)

### 6.1 Automatic save

The automatic online save of [`IE1-ONLINE-SAVE.md`](IE1-ONLINE-SAVE.md) section 0 runs on IE2 with the same policy
(`Ie1AutoSave`: every 2 minutes on the free overworld, on Quit and when the connection drops; 30 calm frames on
the same map, no event, menu or dialogue, the game not writing a save already) and calls IE2's own routines, the
ones the field menu's « Sauvegarde » calls (overlay 51, `0x021696E4`):

| | IE1 FR (`YEEF`) | IE2 FR (`BEEF` = `BEBF`) | How |
|---|---:|---:|---|
| `SaveManager::Save(mgr, slot, async)` | `0x020384E0` (size `0x640`) | `0x0203838C` (size `0x728`) | the same code, the same prologue (buffer at `+0x44`, error at `+0x152`, async at `sp+4`); the menu's call |
| `SaveManager::Poll(mgr)` | `0x02038D48` | `0x02038CDC` | identical instructions (size `0x64`) |
| SaveManager | `0x020C51D0` | `0x020C4BD0` | literal of ov051 `0x02169700` (the menu's `r0`) |
| slot byte | save data `0x020CAC40` `+0x4F4` | save data `0x020CA380` **`+0x4F8`** | ov051 `0x021696FC`: `ldrb r1, [data, #0x4F8]` |
| save screen scene | `0x60` (overlay 46) | `0x60` (overlay 51) | case 6 of the scene factory's switch on `id - 0x5A` (ov000 `0x020FD634`; IE1 `0x020FD2F8`) |

The table is `ie1_save_addresses(cart)` (`Ie1SaveAddresses::save_fn` / `poll_fn`, `mapped()`); the host calls
the routines the table names, never IE1's addresses on IE2. A cartridge without the table (none today) keeps the
game's own save and logs `[online] autosave: off on this cartridge`.

### 6.2 Looks and avatars

IE2 builds a field character exactly as IE1 (the character loader `0x0208A09C`, IE1 `0x020878AC`, and its key
helpers in overlay 15 are the same instructions): the same files (`data_iz/logic/<language>/unitbase.dat`, 96-byte
records with the ID at `+0x42`, `data_iz/logic/wearset.dat`, `data_iz/spr/char/pch|pph|pcb|ppb`, `PackNum
20080626` packs), the same keys (`head * 100 + 50`, `type * 10000 + body * 100 + 50`). So `RemoteLooks` reads
IE2's own files and draws a look or an avatar on IE2 as on IE1; the only difference is the list of character IDs
the server offers (section 5, item 6). Remote players of the other game are still never drawn.

### 6.3 Verified live (headless, Ehime west street save, screenshots kept outside the repository)

- `BEEF`, `NTR_ONLINE_IE2=1 NTR_ONLINE_BOOT_TEST=1 NTR_ONLINE_AUTOSAVE_SECS=10`: in the world at frame 118, a
  first automatic save at frame 610 (`mr12b03` at 5.20 −1.30 −0.50, signal `autosave`), a walk east and south,
  a second save at frame 1218 (10.81 −1.30 −1.99). The saved file started again: in the world at 10.81 −1.30
  −1.99, the place of the last automatic save.
- `NTR_EXIT_FRAME=400`: `saving before quitting`, saved at frame 410, then the `exit` signal.
- `BEBF` (`ie2blizzard.pak`, the same Feu save): saves at frame 610 and on quit, as on Feu.
- `NTR_ONLINE_GHOST_TEST=1 NTR_ONLINE_GHOST_LOOK=10 NTR_ONLINE_SELF_AVATAR=1,1,0,431,0,1084,-,6144,-`: `player
  looks: sprite files read`; the ghost walks as Axel (his head and the Raimon uniform) next to the shop, and the
  leader is drawn with the avatar (Mark's head, the blue outfit), the followers keep their own sprites.

Not checked yet: a save made while a real server session drops (the `Disconnect` reason uses the same path as
on IE1), the « Saved » pill and the save screen's notice in a window (the same code as IE1).
