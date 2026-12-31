# Fair play online

Roadmap `5.2`. What happens when somebody adds mods, edits files or sends made-up messages, and plays online.

The game runs on the player's PC. A determined person can change it, whatever we do. So:

- the **server has the last word** on what counts: money, items, players, levels, speed, results, trades;
- the game's own checks stop the ordinary cases (a mod left on, an edited file, a tool) and tell honest players why;
- nobody is sanctioned automatically. What looks wrong is refused or noted, and a person decides;
- no hardware identifier, no list of programs, no scan of the PC. The game only says what cartridge data it plays.

## What is stopped, and where

| Someone... | Stopped by | What they see |
|---|---|---|
| turns on a mod with `files/`, `overlays/` or `arm9.bin.bps` (folder or `.zip`, put there by hand or by the launcher) | game (`apply_mods`): the whole mod is left out | the launcher's Multiplayer page, then the game, name the mods that are off |
| hides such a file in a music or texture mod | same rule: one such file is enough | same |
| turns on a native mod (`module.json`) | game: not loaded | same |
| turns on HD text, textures or music | nobody: it stays on | |
| installs a harmful `.zip` (path outside the folder, too many files, over 2 GB unpacked) | launcher, at the import | "the mod could not be copied", with the reason |
| puts that `.zip` in `mods/` by hand | game (`ModPackage::open_zip`): refused before anything is unpacked | the mod's error in Pause > Mods |
| puts a picture that says it is huge in a texture mod | game: over 16 times the texture's size, not decoded | the original texture |
| edits the ROM before preparing the game, or the prepared `.pak` | server: the digest is not the known one | a message, the game closes, the online progress is safe |
| replaces game files with `NTR_GAME_FILES` | game: ignored online | |
| sets `NTR_INPUT`, `NTR_REPLAY`, the bot pipe, `NTR_FAST`, `NTR_STALL`, the benchmark | launcher (removed), game (off once connected), unless the server allows test tools | a log line |
| sets `NTR_POKE`, uses savestates, rewind, fast forward, auto A | game: off online | |
| edits the `.ini` | nothing in it changes the game online: speed, savestates, match difficulty and tuning are locked | |
| edits the online `.sav` / `.iesave` on the PC | the server's copy replaces it at the start; an edited upload is checked: `422 progression_rejected` | the launcher says that sending stopped; the server keeps the last good save |
| edits the kept session (`session/<save>.moment`, `.changes`) | the snapshot is sealed with a key the server gives, and the server knows its hash; the changes are checked like any other | the last confirmed state |
| sends a gain the cartridge cannot give (money, friendship, experience, levels, items) | server (`gains.rs`) | the last confirmed state comes back |
| moves too fast, or jumps on the same map | server (`speed_limit_exceeded`) | the others do not see the move |
| claims a match result alone | server: both players' reports must agree, else the match is `disputed`, no rating | |
| replays a ticket or a message, sends malformed ones, floods | server: one-time tickets, numbered batches, limits | the connection closes |
| opens the same character twice | server: the new session replaces the old one | "session opened elsewhere" |

## The digest of the game's data

`hello` carries `game_data`: a SHA-256 of everything the game reads from the cartridge, **after** its mods
(`runtime/src/game_digest.cpp`): header, programs, tables, then each file. It is worked out in the background while the
game starts. Two places where cartridge copying tools differ are left out (what follows the header, the secure area),
so an honest copy is never refused for them. A `.nds` and the package made from it give the same digest:

```sh
ie1 --game-digest path/to/ie1.pak      # YEEF 1eae6bf2...
```

The server knows the twelve European cartridges (IE1, Firestorm and Blizzard, in French, English, Italian and Spanish; each digest
worked out from one copy). Before the server that holds them is in place, or for another good copy, the operator adds the printed line to
`ONLINE_GAME_DATA`; a cartridge without a digest is let in without this check. A game made before the digest sends
none, and is let in unless `ONLINE_GAME_DATA_REQUIRED=true`.

`game_data_modified` and `game_update_required` are final: the game shows a message and closes, and no save is written.

## What cannot be stopped

- **The digest can be forged.** It is what the game says. Someone who rebuilds the game can send the right one: it
  stops edited files, not programmers. Never treat it as proof.
- **A modified game that stays under the limits.** The limits are wide on purpose (an honest player must never meet
  them): small unearned gains are only noted for a person.
- **Seeing more than one should** (a drawn overlay, reading the game's memory) and **playing with a script** outside
  the game: the server only sees plausible moves.
- **A match both players agreed to fake.** The two reports match.

## For developers

- Bots, `NTR_INPUT` and `NTR_FAST` in an online game need a local server started with `ONLINE_DEV_TOOLS=true`: it says
  so in `welcome.dev_tools`. The public server never sets it. The launcher keeps the variables for a server in plain
  HTTP (`localhost`) and removes them otherwise.
- `GET /v1/admin/online/findings` (server, `ADMIN_TOKEN`) lists the characters worth a look.
- Tests: `online_fair_play.rs`, `online_direct.rs`, `gains.rs` (server); `online_bridge_test.cpp`,
  `security_units_test.cpp`, `tools/tests/test_game_digest.py` (game); `mods.rs` (launcher).
