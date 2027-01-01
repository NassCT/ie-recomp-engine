# IE1's data: players, techniques, teams, matches, items, shops, recruitment

*Inazuma Eleven* (French cartridge, `YEEF`) keeps its game data in the same tables as *Inazuma Eleven 2*, with the
same records: [IE2-DATA.md](IE2-DATA.md) describes them field by field, and what it says holds for IE1 unless this
page says otherwise. `tools/ie1_data.py` reads and writes them with the functions of `tools/ie2_data.py`; its JSON
has the same keys, plus `"game": "ie1"`. Found by reading the player's own game next to IE2's and next to what the
game shows; nothing of the game is in this repository.

```sh
python3 tools/ie1_data.py export build/ie1.pak data.json           # or the .nds
python3 tools/ie1_data.py apply build/ie1.pak data.json mods/MyMod  # a mod with the changes, as .bps patches
python3 tools/ie2_music.py list build/ie1.pak                       # the music a mod can replace
```

The mods it writes say `game = YEEF`. The JSON comes from your game: share the mod, not the JSON.

The English (`YEEP`, `config/ie1en`), Italian (`YEEI`, `config/ie1it`) and Spanish (`YEES`, `config/ie1es`) cartridges
have the same tables in their own language folder (`data_iz/logic/en/...`, `data_iz/logic/it/...`,
`data_iz/logic/sp/...`, one per cartridge) with the same records (2 400 players each), the names in their language.
`ie1_data.py` finds the cartridge from the game code of the `.pak` or `.nds` (`build/ie1en.pak`), reads its folder,
writes `"game": "ie1en"` in the JSON and `game = YEEP` in the mod; `apply` refuses a JSON of another cartridge. The
paths below are the French cartridge's.

## The same tables

| Table | IE1 (`data_iz/logic/...`) | Records | IE2 |
|---|---|---|---|
| Players | `fr/unitbase.dat`, `fr/unitstat.dat`, `fr/unitno.dat`, `fr/usearch.dat` | 2 400 (96, 80, 2, 56 bytes) | same files, same records |
| Techniques | `fr/command.dat`, names in `fr/command.STR` | 512 (28 bytes), 331 named | same |
| Partner lists | `fr/cmd_cond.dat` | 64 (12 bytes), 16 used | same |
| Teams | `fr/team.pkb` | 175 (320 bytes) | 305 |
| Formations | `fmt.pkb` | 42 (1 568 bytes) | same |
| Matches | **`fr/games.dat`** | 512 (48 bytes), 202 with an opponent | `games.dat` (no language folder), 374 |
| Match rules | `fr/gamerule.dat` | 256 (72 bytes), 26 used | same |
| Items | `fr/item.dat` | 1 024 (48 bytes), 612 named | 611 |
| Shops | `fr/shop.dat`, names in **`fr/ShopName.dat`** | 64 (64 bytes), 7 that sell | `shopname.dat`, 35 |
| Recruitment | `HeadhuntData.dat` (120 lines), `ScoutData.dat` (255 lines) | level and cost | same |

The letters of the names are IE2's (`config/ie1/charset.tsv` is the same as `config/ie2fr/charset.tsv`). Most of
the players are the same records as in IE2: 2 254 of the 2 400 have the same id, name and stats in both games;
321 of the 331 techniques have the same id and name.

The match rules have the same values as IE2's, objectives of the 4 against 4 matches included (`rules` of the JSON:
`objectives`, `flags`, `first_half`, `text`; `apply` changes `first_half` and `objectives`, as in IE2; do not give
`hold` or `steal` to an 11-a-side match of the story: a level score leaves a black screen, see IE2-DATA.md), and the formations
the same places and points (`formations[].places`; `apply` moves the points, as in IE2; not tried in IE1's matches). The matches' `opponent_filter`
(`games.dat` 0x0D) is exported and applied the same way; its meaning comes from IE2's code, IE1's was not read.

Differences in the records:

- **Teams**: team 21 ("Club de football") has an empty first place before its member: the members list of the JSON
  leaves empty places out, and `apply` keeps a team's places as they are when its members do not change.
- **Matches, music**: IE2 reads `games.dat` 0x12 as a u16, the sequence `P<n>`. IE1 reads two bytes: 0x12, the
  sequence `P<n>` of the match, and 0x13, a second sequence `SR_<nnn>` played with it (0: none). Both are handed
  to the sound code at 0x020FD738 (overlay 1: `ldrb r2, [r0, #0x12]`, `ldrb r3, [r0, #0x13]`), which names them
  with `"P%02d"` and `"SR_%03d"`. The first two matches of the story (Royal Academy, Occult) have 0x0101: `P01`
  with `SR_001`. Exported as `music`, `music_track` and, when 0x13 is set, `music_sr`, `music_sr_track`; `apply`
  takes for each a value that some match of the game has (`music_sr` also 0). Two matches have `P10`, which IE1's
  sound archive does not have (not checked in the game).

## Only in IE1, only in IE2

Not exported yet: IE1's `fr/PracticeData.dat`, `fr/PracticeGame0.dat`, `fr/PracticeGame1.dat` (training);
IE2 has them twice, `...B` and `...F` (Blizzard/Ice and Fire), with `BinderData_B/F`, chosen by `IZ_TYPE` of
`data_iz/INAZUMA.INI` (0 Fire, 1 Ice): both cartridges carry both, and their data files are otherwise the same. IE2 alone has `bgm_collection.bin` (the
music player), `sp_binder.dat`.

## Music

IE1's sequences are in `data_iz/sound/fr/sound.pb`, indexed by `sound.ph` (32-byte records: the file name in
24 bytes, offset, size; one file each: `M01.SMD`, `M01.SWD`, `2D_000.SED`...), where IE2 has `sound.pkh`/`.pkb`
bundles. `tools/ie2_music.py list` reads both: IE1 has 28 sequenced tracks (`M01`...`M05`, `P01`...`P11`,
`E01`...`E09`, `PB01`, `SR_001`...) and 72 streams (`TITLE`, jingles `J01`..., voices `01_1`..., `am0101`...,
`V9901A01`...), and no titles (no music player). A music mod names them as in IE2 (`music/M01.wav`); the sound
driver that plays mods' music (`runtime/src/mod_music.cpp`, on `ie2-dev`) finds a track by the name of its wave
bank (`swdl`), which IE1's banks also carry at 0x20 (`M01.SWD`).
