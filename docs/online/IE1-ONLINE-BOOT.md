# IE1 online start: straight into the world (roadmap 5.2)

Online, like in PokeMMO, the game does not show the publisher logos, the intro movie, the title
screen or the file menu: the save the launcher gave for the session is loaded as « Continue » does,
and the player is in the world about two seconds after the window opens, behind a loading card.
Solo is unchanged (logos, movie, title, menus: the game as on a DS).

- Code: `Ie1OnlineBoot`, `read_ie1_app_state`, `ie1_online_filter_buttons`
  (`runtime/include/ntr/ie1_online_hooks.h`, `runtime/src/ie1_online_hooks.cpp`); host wiring in
  `runtime/src/host.cpp` (`host_boot_reset_parameter`, `tick_online_boot`, `held_buttons`,
  `pen_down`, the card in `draw_imgui_overlays`) and `runtime/src/boot.cpp`; the card is
  `ui::online_loading` (`runtime/ui/ui.cpp`).
- On for an online session of a European IE1 cartridge (`NTR_ONLINE_SERVER` + `NTR_ONLINE_TICKET`,
  `YEEF`, `YEEP`, `YEEI`, `YEES`); `NTR_ONLINE_BOOT_TEST=1` turns it on without a server
  (development only, like `NTR_ONLINE_GHOST_TEST`).
- Nothing of the game's code is changed and nothing is written in its memory but one byte (the
  title menu's cursor, below).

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
`+0xBE = 1` and `+0xC0 = 6` (the menu's cursor on « Multijoueur »). The title menu (`ov003`,
`0x02104450`) reads its cursor once, when it appears: `flags + 0xC0` if not zero, else `5`
(« Continuer ») when there is a save, else `4` (« Nouvelle partie », its only entry then).

The scene manager keeps a stack per screen (depth at `+0x18`, entries of `0x18` bytes from `+0x20`,
the current scene of the top screen at `+0x20 + depth * 0x18 + 4`). Title scenes measured live:
`0x0A` menu, `0x0D` file screen (and its « Chargement effectué » box), `0x0B` name entry (new
game). The overworld scene is `0x83` (already used by `IE1-HOOKS.md`).

The same code is at the same addresses in the four European cartridges; only the BSS moves
(`config/ie1*/dsd/arm9/relocs.txt`: the literal at `0x0203ECC0` is `g_app` = `0x020C4B00` FR,
`0x020C45A0` EN, `0x020C4900` IT, `0x020C49E0` ES; the one at `0x0203ECD0` the title flags =
`0x020C5014`, `0x020C4AB4`, `0x020C4E14`, `0x020C4EF4`: the shifts `-0x560`, `-0x200`, `-0x120` of
`IE1-HOOKS.md`). Only `YEEF` was run (the other dumps are not on the test machine).

## 2. What the engine does online

1. **No logos, no movie, no « Press Start »**: when the launcher gives no reset parameter,
   `boot.cpp` writes `0x15` (`host_boot_reset_parameter`). A parameter the game left for itself
   (its own restart, `NTR_RESET_PARAMETER` from `relaunch`) is kept.
2. **« Continuer » by itself** (`tick_online_boot`, every frame): while the title menu is on
   screen the cursor byte `flags + 0xC0` is set to `5`; the autopilot (`Ie1OnlineBoot`) holds A
   2 frames out of 12 on the menu (`0x0A`) and on the file screen (`0x0D`) until the game asks for
   the story mode. Measured on `YEEF`: in the world at frame 121 (2 s), « Continuer » → file →
   « Chargement effectué » → overworld, the save's own place.
3. While it runs, the player's buttons, the stylus and the bot's input do not reach the game
   (`held_buttons`, `pen_down`), and the window shows the loading card « Entrée dans le monde » (6
   languages) over the game; the online badge stays readable. No fast forward (fair play).
4. **No save yet** (first online start): the game shows only « Nouvelle partie »; A opens the name
   entry (`0x0B`) and the autopilot hands the controls back: the player names the save and plays
   the opening; the first in-game save goes to the server (`IE1-ONLINE-SAVE.md`).
5. **Without the parameter** (another path into mode 4, e.g. the end credits ask for it): A also
   skips the movie and « Press Start » (measured: in the world at frame 526, the logos included).
6. **Never stuck**: an unknown title screen after the file screen, or 40 s without reaching the
   world, hands the controls back (log `[online] start: handed back`).
7. **No return to the title screen**: START on the free overworld opens the game's « Quitter ?
   Voulez-vous quitter la partie et retourner à l'écran titre ? » box (measured on `YEEF`; Select
   alone does nothing, Start + Select and L + R + Start + Select open the same box through Start). Online, START is dropped there
   (`ie1_online_filter_buttons`: story mode, on the overworld, not busy); in menus, events and
   matches it reaches the game as usual. The game's own menu (X) has no « back to title » entry
   (Système: Aide, Paramètres).
8. **Back into the world**: if the game still goes back to its title or startup mode by itself
   (end credits, a game over, its own restart: `g_app` is cleared then the title opens), the
   autopilot starts again and loads the save, as the first time.

Log lines (no word read as a failure by RecompLauncher): `[online] start: straight into the world,
as Continue does`, then `[online] start: starting | continuing | in the world | new game | handed
back (frame N, M frames since the start)`.

## 3. The in-game Save

The game's « Sauvegarde » stays, and every write is sent to the server at once (signal file of
`IE1-ONLINE-SAVE.md`); the chat log says « Partie sauvegardée : ta progression part au serveur. ».
Next to it the game now saves by itself online (every 2 minutes on the free overworld, on Quit and
when the connection drops: `IE1-ONLINE-SAVE.md`, section 0), and its save screen shows « Sauvegarde
automatique : toutes les 2 min et en quittant ». As the automatic save is always on the free
overworld, the start above puts the player back where the last automatic save was.

## 4. Tests

- C++ (`tools/tests/cpp/ie1_online_hooks_test.cpp`, `test_online_boot`): the four address sets,
  the reader (depth, broken pointer, out of RAM), Solo never pressing anything, the whole path
  with a save (cursor, A rhythm, file screen, story mode), re-entry after a return to the title,
  the startup mode, the new game hand-back, the unknown screen and the time limit, the START
  filter (free overworld only).
- Static guards (`tools/tests/test_ie1_online_hooks.py`, `test_online_boot_static_guards`): only
  online or with the test variable, European IE1 only, the game's own reset parameter first, no
  fast forward.
- Live on `YEEF` (headless with `tools/bot/drive.py serve ... NTR_ONLINE_BOOT_TEST=1`, and with
  `NTR_ONLINE_SERVER`/`NTR_ONLINE_TICKET` pointing to a closed port): with a save, without a save,
  without the parameter (`NTR_RESET_PARAMETER=0`), a forced return to the title (`poke` of
  `g_app + 8`), START on the overworld (nothing), START in the X menu (menu stays), a stylus held
  during the start (ignored), Solo (logos as before). Windowed on Xvfb for the card.

## 5. Ideas not done yet (PokeMMO model)

- **Resume at the exact last online position** rather than the last automatic save (at most 2
  minutes old): the server knows the last `map_id` and coordinates (`client_move`); a warp needs the
  game's map-change routine. Done for the common case by the automatic save (`IE1-ONLINE-SAVE.md`).
- **Shorter start**: answer the « Chargement effectué » box without waiting for its animation, or
  load the save without the file screen (the loader behind « Continuer »); fast forward behind the
  card was left out (fair play guard).
- **A dropped match**: if the connection or the game ends inside a story match, the next start is
  at the last save (before the match), which matches the game's own rules.

## Mods and the game's files

Online, everyone plays the same game. `apply_mods()` (`runtime/src/mods.cpp`) leaves out every mod
that replaces a file or an overlay of the game (the randomizer, a translation), `mods_native_load`
leaves out the native ones, and the loose files of `NTR_GAME_FILES` are not read. Mods that only
hold HD text, HD textures or music stay on. The log names each mod left out.
