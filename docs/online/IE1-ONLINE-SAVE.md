# IE1 online save: sent during the session (roadmap 5.2)

Online, like in PokeMMO, the player should not have to think about saving: the progress lives on
the server. In this engine the progress is the game's own save (the `.sav` file of `NTR_SAVE`);
the launcher already downloads the server's copy before a session and sends it back after the
game exits (`PUT /v1/online/saves/current`, launcher `src-tauri/src/lib.rs`, `online_play`). This
page describes how the game **saves by itself** (section 0) and how the save is also sent
**during** the session (sections 1 and 2).

With a server that announces `state` (test only), none of this runs: see [`STATE-PROTOCOL.md`](STATE-PROTOCOL.md), section 8.

## 0. The automatic save (engine, done)

Online the game saves by itself, silently, as PokeMMO does:

- **When**: every 2 minutes of play (`kIe1AutoSaveDefaultSecs`; `NTR_ONLINE_AUTOSAVE_SECS`, 10 to
  3600, for tests), when the player quits (the online menu's Quit, closing the window,
  `NTR_EXIT_FRAME`) and when the connection drops (state `Connected` → `Disconnected`).
- **Only at a safe moment** (`Ie1AutoSave::safe`): story mode with no mode change asked, the free
  overworld (no movie), not busy (no event script, dialogue, door fade, menu or subscreen: the
  same reading as the presence, `IE1-HOOKS.md`), the player's entity found, a known map, and the
  game not writing a save already (`SaveManager + 0x44 == 0`); and that for
  `kIe1AutoSaveSettleFrames` (30 frames) in a row on the same map. A match, a cutscene, the title
  and the online start are never saved. A wanted save waits for the next calm moment.
- **How**: the engine calls the game's own routine, the one the field menu's « Sauvegarde » calls
  (`ov046` `0x02166780`): `SaveManager::Save(manager, slot, async = 1)` at `0x020384E0` writes the
  whole game into a heap buffer (team, items, flags, play time, the save counter, and the map and
  position of `FieldPlace`) and starts the card write; `SaveManager::Poll(manager)` at
  `0x02038D48` answers 1 while it writes, 0 when done (buffer freed), < 0 on a card error. Found
  from the save's magic `INAZUMA_11_EU` (literal at `0x020383A8`) and its only caller in `ov046`.
  The manager is `data_020c51d0` on `YEEF` (`0x020C4C70` `YEEP`, `0x020C4FD0` `YEEI`, `0x020C50B0`
  `YEES`: relocation of `0x0203EE60` in `config/ie1*/dsd/arm9/relocs.txt`), the slot the byte at
  save data `+ 0x4F4` (`0x020CB134` on `YEEF`), read as the menu does. The routines are at the same
  addresses in the four European cartridges (`func_020384e0`, `func_02038d48`, same sizes).
  IE2 (`BEEF`, `BEBF`) has the same routines at its own addresses (`0x0203838C`, `0x02038CDC`,
  manager `0x020C4BD0`, slot at save data `+ 0x4F8`): [`IE2-HOOKS.md`](IE2-HOOKS.md) section 6. The
  host calls the routines of the cartridge's table (`Ie1SaveAddresses::save_fn` / `poll_fn`).
- **Where from**: `autosave_guest_hook` in `runtime/src/host.cpp`, installed with
  `set_task_frame_hook` by the online start only (never in Solo). The `Task_RunAll` hook
  (`runtime/src/task.cpp`) calls it once all tasks had their turn, between two frames of the
  game's main loop (`0x0203F6C8`, before the scenes update), on the shared registers (the save's
  card read may switch threads), then gives the caller its registers back. No sound, no screen:
  the menu's jingle (`0x0203B33C`, sound `0x13`) is not played.
- **What the player sees**: a small « Saved » pill in the top corner across from the online badge
  (`ui::online_saved`, 2.5 s, 6 languages; the Japanese glyphs are in the embedded subset). The
  chat log stays quiet (the « Game saved » line is for the player's own saves). While the game's
  own save screen is open online (scene `0x60` on the bottom lane of the SceneManager,
  `ie1_save_screen_open`), the pill says « Automatic save: every 2 min and when you quit »: the
  field menu's « Sauvegarde » asks for this automatic save instead of opening the game's screen
  (`IE1-ONLINE-BOOT.md`, section 4); the screen can only come from a script of the game.
- **Resume at the last online position**: the automatic save is always made on the free overworld,
  so the online start (`IE1-ONLINE-BOOT.md`) puts the player back where the last
  automatic save was, at most 2 minutes of play earlier (checked: a save made after a walk
  reloads at the same coordinates). No warp is needed.
- **Interval**: the player's own save restarts it; a refused save (the game's answer is not 0, or
  its write does not end in 600 frames) is tried again 30 s later.
- **Log** (no word read as a failure by RecompLauncher): `[online] autosave: every N s ...`,
  `[online] autosave: in the world, <map> at x y z`, `[online] autosave: saved (<reason>, <map> at
  x y z, frame F, save N of the session)`, `[online] autosave: saving before quitting`.
- **Tests**: `test_online_autosave` in `tools/tests/cpp/ie1_online_hooks_test.cpp` (addresses of
  the four cartridges, the safe states, the interval, the settle frames, a refused or endless
  write, Quit during a save, the player's own save, the save screen, the signal's reason) and
  `test_online_autosave_static_guards` in `tools/tests/test_ie1_online_hooks.py`. Live on `YEEF`,
  headless (`tools/bot/drive.py serve ... NTR_ONLINE_BOOT_TEST=1 NTR_ONLINE_AUTOSAVE_SECS=10`):
  a save at frame 610, the signal `autosave`, a walk then a save, a reload at the saved
  coordinates, `NTR_EXIT_FRAME` (saved on quit, then the `exit` signal), the field menu open for
  700 frames (no save until it closed), the game's own save (still works, signal `game_saved`,
  the next automatic save 2 minutes later); windowed on Xvfb for the pill (French, Japanese) and
  the save screen's notice.

## 1. What the game does (engine, done)

- Each time the game has written its save file in full (`card_save_writes()` in
  `runtime/src/arm7_card.cpp` changes; the file is written on the card thread, atomically), the
  host (`online_save_tick` in `runtime/src/host.cpp`, online only) writes a **signal file**, one
  line of JSON, atomically (temporary file then rename):

  ```json
  {"version":1,"seq":3,"reason":"game_saved","at_unix_ms":1797887470059,"map_id":1202,"save_writes":2}
  ```

  - path: `NTR_ONLINE_SAVE_SIGNAL` if the launcher sets it, else `<NTR_SAVE>.online.json`;
    nothing without a save file (logged once);
  - `reason` is `game_saved` (the player saved), `autosave` (section 0) or `exit`;
  - `seq` starts at 1 for each session and only grows; `save_writes` counts the complete writes
    of the save file since the game started; `map_id` is the last online map
    (`map_code_to_id`, 0 when unknown);
  - `exit` is written once when the game quits (after `card_flush()`, so the file on disk is
    final).
- The chat log shows « Game saved: your progress goes to the server. » (translated) when the
  player saved; an automatic save only shows its small « Saved » pill.
- Once a second it reads the launcher's **status file** `<signal>.status` (section 2) and the
  online menu's footer shows it: « sent to the server 2 min ago », « being sent… », « not sent
  yet, the launcher tries again », or, without a status file, « sent each time the game saves »
  / « saved by the game, the launcher sends it ».
- Solo mode never writes or reads these files (`online_save_tick`, once a frame in
  `host_present`, returns when `online_rules()` is false; `NTR_ONLINE_BOOT_TEST` turns it on
  without a server, for the tests).
- Pure helpers, unit-tested in `tools/tests/cpp/ie1_online_hooks_test.cpp`:
  `online_save_signal_json` and `parse_online_save_status` (`runtime/src/ie1_online_hooks.cpp`).

## 2. What the launcher must do (to implement in `NassCT/ie-recomp`)

In `online_play`, around the game process (it already keeps `save_path`, `base_version` and the
save read before the launch):

1. **Before launching**: delete `<save_path>.online.json` and `<save_path>.online.json.status`
   (a status left by an earlier session would be shown as current). Optionally set
   `NTR_ONLINE_SAVE_SIGNAL` to another path; the default is fine.
2. **While the game runs**, watch the signal file (polling its modification time every 2 s is
   enough). On a new `seq`:
   - read the `.sav`; skip it when it is not valid or empty (`saves::read`) or when its bytes are
     those last sent;
   - send it with `online_save_upload(base_version, data)`; on success keep the returned version
     as the next `base_version` and the bytes as « last sent »;
   - **pace the uploads**: the server accepts 30 uploads per account per hour
     (`onl_sav:<account>` window in `ie-recomp-server`, `crates/server/src/online/mod.rs`). Send
     at most one every **3 minutes** (20 per hour, room left for the exit and a retry): a signal
     that comes sooner marks the save as pending, and the newest file is sent when the 3 minutes
     are over.
   - `429`: wait for `Retry-After`, keep it pending. Network errors: retry after 1 minute.
   - `409 version_mismatch`: the server's copy changed (another device): stop sending during this
     session and report it (as today after the session); never overwrite the server's copy.
   - `422` (refused save: other cartridge, progression limits…): stop sending, report the code.
3. **Write the status file** `<signal>.status` atomically after each step, one JSON object:

   ```json
   {"state":"uploaded","version":12,"at_unix_ms":1797887470059}
   {"state":"pending","at_unix_ms":1797887470059}
   {"state":"uploading","at_unix_ms":1797887470059}
   {"state":"error","error":"rate_limited","at_unix_ms":1797887470059}
   ```

   `state` is required; `error` is the server's code (letters, digits, `_` and `-` only are
   kept); the file stays under 4 KiB.
4. **When the game exits** (signal `exit`, or the process ends without it after a crash): the
   upload it does today, now only if the bytes differ from those last sent, without waiting for
   the 3 minutes (if the server answers `429`, retry after `Retry-After` while the launcher is
   open, and say so in the Multiplayer page).
5. The `online-save-synced` event stays as it is (the launcher's Multiplayer page shows the
   result of the last upload).

## 3. Still open

- **Pacing with the launcher**: an automatic save every 2 minutes gives a signal every 2 minutes;
  the launcher's 3-minute pacing (section 2) sends the newest file, so the server's limit (30 per
  hour) is kept.
- The other European cartridges (`YEEP`, `YEEI`, `YEES`) use the same routines at the same
  addresses (relocations) but were not run (their dumps are not on the test machine).
- The quick save of the touch controls and the Android resume slot stay off online (fair play).
- The online start puts this save in the game by itself: [`IE1-ONLINE-BOOT.md`](IE1-ONLINE-BOOT.md).
