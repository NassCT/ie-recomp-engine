# Online start: straight into the world (roadmap 5.2)

Online, like in PokeMMO, the player is in the world a second or two after the window opens, behind
a loading card. The game's logos, movie, title, file menu, save screen and « Chargement effectué »
box do not run at all: the engine puts our own save state in the game's variables and opens the
story mode. No button is pressed for the player and the backup chip is not read. Solo is unchanged
(logos, movie, title, menus: the game as on a DS).

- Code: `runtime/src/online_start.cpp` (guest side), `runtime/src/online_start_state.cpp` and
  `runtime/include/ntr/online_start.h` (addresses, name, the card's life; pure), the kept game in
  `runtime/src/savestate.cpp` (`fresh_state`), host wiring in `runtime/src/host.cpp`
  (`host_online_start`, `host_boot_reset_parameter`, `host_request_reset`, `tick_online_boot`).
- On for an online session of a European IE1 cartridge or a European IE2 one (`NTR_ONLINE_SERVER` +
  `NTR_ONLINE_TICKET`; IE2 also needs `NTR_ONLINE_IE2=1`). `NTR_ONLINE_BOOT_TEST=1` turns it on
  without a server (development only), `NTR_ONLINE_BOOT_NAME` then gives a new character's name.

## 1. How the game starts (found in `arm9.bin` and `ov003`, live on `YEEF`)

The application object `g_app` (`0x020C4B00` on `YEEF`, in the BSS) holds the mode asked for at
`+0x08` (0: none), the current mode at `+0x0C` and the mode's scene manager at `+0x30`. The
switcher `0x0203EAD8` changes mode when `+0x08` is set (`0x0203E2FC` is the setter). Modes:

| Mode | What | Overlay |
|---:|---|---|
| 4 | startup: Nintendo and Level-5 logos (about 330 frames, they cannot be skipped), the intro movie, « Press Start » | 4, then 88 (movie) |
| 1 | title: the menu (« Nouvelle partie », « Continuer », « Multijoueur »), the file screen, the name entry | 3 |
| 3 | story: the overworld | 0 |
| 2 | match | 1 |

At start (`0x0203EBA4`) the game reads the console's reset parameter (`OS_GetResetParameter`,
`0x027FFC20`): `0` opens mode 4; `0x15` or `0x16`, the parameter the wireless mode (`ov014`) leaves
when it restarts the console, opens **mode 1 directly**, with the title flags (`0x020C5014`)
`+0xBE = 1` and `+0xC0 = 6` (the menu's cursor on « Multijoueur »).

The scene manager keeps a stack per screen (depth at `+0x18`, entries of `0x18` bytes from `+0x20`,
the current scene of the top screen at `+0x20 + depth * 0x18 + 4`). Title scenes measured live:
`0x0A` menu, `0x0D` file screen (and its « Chargement effectué » box), `0x0B` name entry (new
game). The overworld scene is `0x83` (already used by `IE1-HOOKS.md`).

The same code is at the same addresses in the four European cartridges; only the BSS moves
(`config/ie1*/dsd/arm9/relocs.txt`: the literal at `0x0203ECC0` is `g_app` = `0x020C4B00` FR,
`0x020C45A0` EN, `0x020C4900` IT, `0x020C49E0` ES; the one at `0x0203ECD0` the title flags =
`0x020C5014`, `0x020C4AB4`, `0x020C4E14`, `0x020C4EF4`: the shifts `-0x560`, `-0x200`, `-0x120` of
`IE1-HOOKS.md`). Only `YEEF` was run (the other dumps are not on the test machine).

## 2. What « Continuer » and « Nouvelle partie » do once their screens are done

| Step | IE1 (`YEEF`) | IE2 French |
|---|---|---|
| start of the application (asks for the first mode, opens it) | `0x0203F500` | `0x0203F600` |
| mode switch | `0x0203EAD8` | `0x0203EBD0` |
| save manager: give me a buffer | `0x02039674` | `0x02039700` |
| save manager: put the buffer in the game's variables (`Apply`) | `0x02039164` | `0x020390F8` |
| the field places the player (8: where the save says) | `0x0209AC74` | `0x0209DB04` |
| new game: characters, objects, field, own team, opening script | `0x02085934`, `0x0208E870`, ov015 `0x02131034`, `0x01FFCB50`, `0x020526CC` | `0x02088110`, `0x02091060`, ov015 `0x02131E34`, `0x01FFC738`, `0x02052890` |
| field menu: the item chosen (6: « Sauvegarde ») | ov000 `0x020FFA78` | ov000 `0x020FFD08` |

`Apply` takes the save's 0xFFC0 bytes after the header, at `manager + 0x44`. The main program's code
is at the same addresses in the four European IE1 cartridges; overlays 0 and 15 and the data move
with the BSS shift (`online_start_addresses`). Only `YEEF` and IE2 `BEEF` were run.

## 3. What the engine does online

1. **The save is checked before the game runs** (`host_online_check_save`): a save that is
   damaged, shortened or unknown stops the start with a message. Nothing is written, sent or
   replaced (exit code 3, no save signal). An empty save (all `0xFF`, or a header with nothing
   used) is a new character.
2. **The application starts** with the reset parameter `0x15` (no logos). The mode it asks for is
   not opened. At that point the whole machine is kept in memory (`fresh_state`).
3. **The state goes in**: the image's bytes in the manager's buffer, `Apply`, the player's place,
   then the story mode is asked for. The screens stay black under the card.
4. **A new character**: the same steps as « Nouvelle partie » after its name screen, with the name
   the server gave (20 letters of the game's alphabet; up to 15 s are given to the server, then
   « Player » until the name comes). The opening then plays as in Solo, without the cartridge's two
   notices (« Ce jeu est une œuvre de fiction », « N'essayez pas de les reproduire »): the event
   script 92010100 shows them as pictures with a wait for a button before its movie, and those
   commands do nothing online (`on_event_command`; no other script of IE1 has such a group). IE2 (script 21010000) shows
   them as small scenes with one sprite (commands `0x202C`/`0x202D` instead of `0x2001`/`0x2002`): they are
   passed over the same way, and it is the only one of the 3,459 event scripts read with such a group before a
   movie. Nothing is sent to the server until the player can walk around: whoever quits during the opening sees it
   again, and the online menu says so.
5. **The card** « Entrée dans le monde » stays until the story mode lights both screens again (or
   one, for a second). Buttons, stylus and bot input do not reach the game meanwhile. After 40 s
   it goes away whatever happens.
6. **Back into the world**: when the game asks for its title or startup mode (credits), or resets
   the console (a lost match: `OS_ResetSystem`, after the game's own fade), the machine goes back to
   the moment kept in step 2 and the world is opened from the last save. The window, the connection
   and the badge stay, and nothing of the match is left in memory. The game's clock is set to the
   time of day again. Closing the mode by hand was tried first: from the middle of a match, scenes
   left pointers behind and the field did not open.
7. **START on the free overworld** (« Quitter ? ... retourner à l'écran titre ? ») is dropped
   (`ie1_online_filter_buttons`); in menus, events and matches it reaches the game.

## 4. The in-game Save

« Sauvegarde » in the field menu opens nothing online: the menu closes, our automatic save is asked
for at once and the notice « Automatic save: every 2 min and when you quit » shows for 3 s. The automatic save
itself is in [`IE1-ONLINE-SAVE.md`](IE1-ONLINE-SAVE.md), section 0.

## 5. Tests

- C++ (`tools/tests/cpp/ie1_online_hooks_test.cpp`, `ie2_online_hooks_test.cpp`): the addresses of
  each cartridge, the name's letters, the card's life, the START filter; static guards in
  `tools/tests/test_ie1_online_hooks.py`.
- Live, headless (`tools/bot/drive.py`, `NTR_ONLINE_BOOT_TEST=1`), **every frame of the start
  captured**: with a save, without one, and each return to the world. Seen on `YEEF` and `BEEF`: black or white
  screens, then the world (or the opening of a new game) lighting up; the title's overlay (3) and
  the logos' (4) are never loaded. Returns: the title and startup modes asked for from the field and
  from a match (`poke` of `g_app + 8`), the console reset called in a match (IE1), 12 returns in a row
  then a save and a walk, a new character before its first save. Damaged, shortened and empty
  files: the game stops and the file is unchanged. Windowed on Xvfb for the card. Solo: logos,
  movie and title as before.
- Not tried: a match really lost, the end credits, IE1 English, Italian and Spanish (addresses from
  the relocations only), a start against a real server.

## 6. Not done

- **Provisional**: only the way in is ours. The automatic save still calls the game's own
  `SaveManager::Save` and the whole image is sent; [`STATE-PROTOCOL.md`](STATE-PROTOCOL.md) replaces
  that (the server keeps the state, batches of changes).
- Returning to the exact dialogue, scene or match: [`STATE-PROTOCOL.md`](STATE-PROTOCOL.md).

## Mods and the game's files

Online, everyone plays the same game. `apply_mods()` (`runtime/src/mods.cpp`) leaves out every mod
that replaces a file or an overlay of the game or changes its main program's data (the randomizer, a translation), `mods_native_load`
leaves out the native ones, and the loose files of `NTR_GAME_FILES` are not read. Mods that only
hold HD text, HD textures or music stay on. The log names each mod left out.
