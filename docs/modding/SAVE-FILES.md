# Save files: `.iesave` and `.sav`

Roadmap 4.9. The game's progress is kept in a file of our own, `saves/<name>.iesave`: readable, checked, versioned.
The `.sav` next to it, the image of a DS cartridge's save chip, is an **export** written at the same time, byte for byte
what the chip would hold: the launcher, the save editors, the cloud, other emulators and older builds go on using it.

Code: `runtime/game/save_file.cpp` (the format), `save_vault.cpp` (the files on disk), `runtime/src/arm7_card.cpp` (the
hooks). Contents of a save: `runtime/game/layout/ie1.tsv`, `ie2.tsv` (the tables both the engine and the tools read);
history of the discovery: [`IE1-SAVE.md`](IE1-SAVE.md), [`IE2-SAVE.md`](IE2-SAVE.md).

```sh
python3 tools/ie_save.py import my.sav my.iesave
python3 tools/ie_save.py export my.iesave my.sav      # the same bytes as the .sav it came from
python3 tools/ie_save.py check my.iesave
python3 tools/ie_save.py seal edited.iesave out.iesave  # after a change by hand
python3 tools/game_layout.py share                    # how much of a save is understood
```

A save holds its player's name: none goes into a repository.

## How a save travels

The game fills one buffer with its whole state in one call (`SaveFile_Write`, `0x020384E0` on `YEEF`, `0x0203838C` on
`BEEF`), then hands it to a small class of its own (`SaveChip`) that drives the CARD library and its thread. That class is
where we answer (`config/<game>/hle.tsv`): the buffer is taken as it is, whole and from one moment, and no part of the
DS save chip runs. Loading is the reverse: `SaveChip_Read` is answered from our file.

| Function | YEEF | BEEF | What it does now |
|---|---|---|---|
| `SaveChip_IsPresent` | `0x02035C78` | `0x02035DEC` | always there |
| `SaveChip_Read` | `0x02035CE0` | `tools/carry_names.py` | copies from the save in memory |
| `SaveChip_Write`, `SaveChip_WriteAsync` | `0x02035DE8`, `0x02035F04` | | takes the buffer |
| `SaveChip_IsDone` | `0x02035CA8` | | at once |

`NTR_SAVE_FORMAT=chip` goes back to the imitated chip and the `.sav` alone. The Japanese IE1 (`YEEJ`) keeps the chip, and
its save is kept in both files too, without named fields (`"layout": "none"`).

## The file

JSON in UTF-8. Numbers are whole numbers; `0x...` texts are hexadecimal.

| Key | What |
|---|---|
| `format` | `"ie-recomp-save"` |
| `version` | of the structure of the file: 1 |
| `layout` | `"ie1"`, `"ie2"`, or `"none"` (another game, a chip never used): then everything is in `unread` |
| `cartridge` | the game code, `"YEEF"` |
| `saved_at`, `saved_by`, `engine` | when (UTC), by what (`game`, `update`, `import`, `repair`...), engine version |
| `checksum` | CRC32 of the 65 536-byte image the file stands for |
| `replay` | the game's optional block is there: the teams received in Contact Mode ([`SHARED-TEAMS.md`](SHARED-TEAMS.md)), not a match replay as its name says |
| `wrong_checksums` | only for a save whose own checksums were already wrong: kept as they were |
| `state` | the fields, by name: `state.profile.money`, `state.story.step`, `state.players[]`... |
| `unread` | the bytes no field covers: `{"at", "in", "bytes"}` or `{"at", "in", "fill", "count"}` |

- A record that is all 0 is left out; the others carry their `slot`. Lists of flags hold the numbers of the bits set.
  `items` and `variables` hold only what is not 0.
- Texts use the game's letters. A text with a byte that is not a letter is `{"text", "bytes"}`, and the bytes count.
- A byte that is 0 and that no field covers is not written. The game's own checksums are not either: they are computed.

**Versions.** A field added to a layout needs no new version: an older file has those bytes under `unread` and reads the
same. A field renamed or removed raises `kFormatVersion` and adds a step to `upgrade()` (`save_file.cpp`). A file from a
newer engine is never rewritten: the `.sav` is used and the file is kept in the history.

## On disk

Each file is written under a temporary name, handed to the disk (`fsync`) and renamed. A commit is four steps: a note
(`.iesave.part`: the checksum of the new save and the fingerprint of the `.sav` it replaces), our file, the `.sav`, the note removed. Cut anywhere, the next start gets
the old save or the new one, whole.

`saves/history/<name>.sav/` holds the last 3 complete saves (`NTR_SAVE_HISTORY`), `index.json`, and what was set aside
(`replaced-`, `removed-`, `damaged-` and a date; the last 20 of each kind are kept).

| At the start | What the game gets |
|---|---|
| both say the same | our file |
| no `.iesave` (every older save) | the `.sav`; our file is made from it |
| the `.sav` is another save (editor, cloud, copy by the player) | the `.sav`; ours goes to the history |
| a commit was cut before the `.sav`, and the `.sav` is still the one it was replacing | our file; the `.sav` is written again |
| a commit was cut, and the `.sav` was changed since (editor, import, older kit) | the `.sav`; ours goes to the history |
| the `.sav` is held by another program for more than a second | our file; nothing is moved |
| the `.sav` is cut or its checksums are wrong, ours is right | our file; the bad `.sav` goes to the history |
| our file is cut, changed by hand or from a newer engine | the `.sav`; the file goes to the history |
| both are damaged | the newest good copy of the history |
| the `.sav` was removed (the launcher's « new game ») | a new game; our file goes to the history |

## The table behind it, and memory

Each row of `layout/<game>.tsv` also says where the bytes come from in memory (`save_data+0x4C0`): the same table gives
`runtime/game/state.h`, the running game by name (`game_state()->money()`), for both games and all European cartridges. Its
addresses are found on each cartridge by `tools/game_layout.py`, and compared with the cartridge's own code at the start:
with a wrong table there is no state and a line in the log, never a write at a wrong place. At each save the engine also
compares the copied blocks with that memory (`[game] save compared with the game's memory`).
