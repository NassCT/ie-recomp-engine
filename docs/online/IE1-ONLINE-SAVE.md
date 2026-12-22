# IE1 online save: sent during the session (roadmap 5.2)

Online, like in PokeMMO, the player should not have to think about saving: the progress lives on
the server. In this engine the progress is the game's own save (the `.sav` file of `NTR_SAVE`);
the launcher already downloads the server's copy before a session and sends it back after the
game exits (`PUT /v1/online/saves/current`, launcher `src-tauri/src/lib.rs`, `online_play`). This
page describes how the save is also sent **during** the session.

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
  - `seq` starts at 1 for each session and only grows; `save_writes` counts the complete writes
    of the save file since the game started; `map_id` is the last online map
    (`map_code_to_id`, 0 when unknown);
  - `reason` is `game_saved`, or `exit` once when the game quits (written after `card_flush()`,
    so the file on disk is final).
- The chat log shows « Game saved: your progress goes to the server. » (translated).
- Once a second it reads the launcher's **status file** `<signal>.status` (section 2) and the
  online menu's footer shows it: « sent to the server 2 min ago », « being sent… », « not sent
  yet, the launcher tries again », or, without a status file, « sent each time the game saves »
  / « saved by the game, the launcher sends it ».
- Solo mode never writes or reads these files (`online_save_tick` returns when
  `online_rules()` is false).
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

- **A save without a save point**: IE1 writes its save only when the player saves in the game
  (the game's own menu or save points). The signal makes every such save reach the server at
  once, but progress since the last in-game save is still lost if the game is closed. A true
  PokeMMO autosave would make the game write its save by itself at safe moments (a map change,
  every few minutes in the overworld, not during a dialogue, a match or a menu): it needs the
  game's save routine and its calling convention for each European cartridge (`YEEF`, `YEEP`,
  `YEEI`, `YEES`), to study before any hook (nothing is written into the game's memory today).
- The quick save of the touch controls and the Android resume slot stay off online (fair play).
- The online start loads this save by itself, as « Continue » does, and the in-game « Sauvegarde »
  stays the moment the progress is sent: [`IE1-ONLINE-BOOT.md`](IE1-ONLINE-BOOT.md).
