# Translating IE2: the text and how to put it back

How to translate *Inazuma Eleven 2* (French cartridges, `BEEF` Tempête de Feu and `BEBF` Tempête de Glace, which share it) into another language with
`tools/ie2_text.py` (feuille de route 4.2.a). A translation is a mod of `.bps` patches: it carries no game data,
so it can be shared.

```sh
python3 tools/ie2_text.py export build/ie2fr.pak build/text/fr.json   # or the .nds: every place and its text
python3 tools/ie2_text.py check  build/ie2fr.pak my-language.json     # what does not fit
python3 tools/ie2_text.py apply  build/ie2fr.pak my-language.json mods/MyLanguage --language en
```

1. `export` writes the game's 82 000 places and their French text in a JSON file. It is the game's text: keep it to
   yourself (under `build/`, never in a repository).
2. Translate a copy. Keep only the places you change if you like: what is not in the file, or is the same as the
   game, stays French. Several files in a folder are read together (`apply build/ie2fr.pak my-language/ ...`).
3. `check` lists the problems; `apply` refuses the errors and writes the mod with the warnings.
4. Put the mod's folder in `mods/`. With `--language`, its `mod.ini` says `type = translation` and the language:
   the launcher (0.1.18 and later) offers it in Settings, Language, "Game text", and keeps one translation on at a
   time; otherwise turn it on in the Mods page. `export ... --mod mods/MyLanguage`
   reads the text back with the mod over the game.

## The places

| Place | What | Where in the game |
|---|---|---|
| `evet:<file>:<record>` | the lines of the event scripts (dialogues, messages, places, goals) | `data_iz/script/fr/evet.pkb` |
| `mcht:<file>:<record>` | the lines of the match scripts | `data_iz/script/fr/mcht.pkb` |
| `movie:<name>:<record>` | the subtitles of the movies (`op00` is the opening) | `data_iz/movie/txt/fr/<name>.dat` |
| `command.str:<offset>` | the names and descriptions of the special techniques | `data_iz/logic/fr/command.str` |
| `item.str:<offset>`, `unitbase.str:<offset>`, `sp_binder.str:<offset>`, `rpgtitle.str:<offset>` | the items, the players' profiles, the binder, the titles | `data_iz/logic/fr/` |
| `item.dat:<offset>` | the names of the items (32 bytes) | `data_iz/logic/fr/item.dat`, records of 48 bytes |
| `teamtitle.dat`, `clearcondition.dat`, `schinfo.dat`, `clubinfo.dat`, `livetalk.dat`, `movie_view.dat`, `binderdata*.dat`, `gmapbase*.dat` `:<offset>` | the titles of a team, what wins a match, the schools, the regions, what players shout in a match, the movies to watch again, the binder's lists, the places of the map | `data_iz/logic/fr/`, records of a fixed size: a string keeps its room |
| `blogpost.dat:<offset>`, `blogres.dat:<offset>` | the club's blog: titles, posts, comments | `data_iz/script/fr/` |
| `shopname.dat:<line>` | the shops' names, one a line | `data_iz/logic/fr/shopname.dat` (a line can be longer) |
| `bgm_collection.bin:<offset>` | the titles of the music | `data_iz/logic/fr/`, records of 144 bytes |
| `jinmyakudata.dat:<offset>` | the messages of the contacts' network ("Jimmy Mach a rejoint votre équipe!") | `data_iz/logic/fr/`: each string follows its length (u16, rounded up to even), so a translation keeps within the original's bytes |

Lines starting with `■` or `★` are the developers' notes (debug messages, in Japanese): the player never sees them.

## Rules of the text

- `\n` starts a new row and `\f` a new page of the dialogue box, written as the two characters, as the game has them.
  A page has 3 rows; a row has 237 pixels of the game's font (the widest of the French lines). `check` warns past
  that, as the text would leave the box.
- `%s` and `%d` are filled in by the game (a name, an item, a number): keep each of them.
- **Every Latin letter of Europe works**: Polish, German, Turkish, Czech, Romanian... The game's fonts have those of
  French, Spanish, Italian and Portuguese; `apply` draws the others it meets (ą, ł, ż, ß, ğ, ş, ő, č, ș... 138 letters,
  `tools/ntr/letters.py`) in the four sizes and puts the fonts in the mod. The fonts also have
  the hiragana and katakana, but no kanji, no Cyrillic and no Greek: `check` names a letter nothing can draw. The added
  letters show in the original interface with any version of the game, and in the new one from the version after this
  change.
- A line of the scripts can be longer or shorter than the French one: the game finds it by the step of the script
  that shows it, not by its place in the file (checked in the game: Mark's mother's lines in English, longer and
  shorter, at the start of a new game). A string of a `.str` table keeps the room it has (up to the next string).

## The formats

**`evet.pkb`, `mcht.pkb`** (and their index `.pkh`, "PackNum 2008": a key, an offset and a size per file): each file
is LZ10-compressed. Unpacked: a `u32` size of the rest, then records until the end:

| Offset | Size | Field |
|---|---|---|
| 0x00 | 2 | Step of the script (`eve.pkb`, `mch.pkb`) that uses the record; in order, sometimes twice |
| 0x02 | 2 | Kind: 1 a line, 2 a file name (a map, a sound, not text), 3 a place or a goal |
| 0x04 | 2 | Size of the record: 8 + the text + 2 NULs, rounded up to 4 |
| 0x06 | 2 | ? (0 for the developers' notes, a small number for the others) |
| 0x08 | | Text, NULs to the end of the record |

All 3 459 + 180 files of the French cartridge write back byte for byte (`test_ie2_text.py`).

**Subtitles** (`movie/txt/fr/*.dat`): records `[u32 first frame][u32 last frame][u32 size][text, NUL, padding to 4]`,
until a first frame of `0xFFFFFFFF` (the same format as IE3, `tools/ntr/text.py`).

**Tables of records** (`item.dat`, `teamtitle.dat`...): a string in a field of each record; its room goes up to the
first byte of data of any record (`RECORDS` in `tools/ie2_text.py`). In these tables a new row is a real line break
(`\n` in the JSON), not the two characters of the scripts.

**`.str` tables**: a string starts every 32 bytes; the record tables (`command.dat`, `item.dat`, `unitbase.dat`)
give the index of their strings ([`IE2-DATA.md`](IE2-DATA.md)).

## The menus

IE2 draws its menus as pictures (`data_iz/pic2d/menu/fr`, `pic2d/title/fr`, `pic3d/fr`), in the formats of IE3:
`tools/image.py` reads and edits them (its help, `python3 tools/image.py --help`, explains `images.json`: erase,
text, draw, keep, frames).
On IE2 it finds the names in small letters (`.spf_`, `.spl`, `.spd`) and writes with IE2's letters and font
(`font12`, `font8`).

```sh
python3 tools/image.py export build/ie2fr.pak mods/MyLanguage build/images --only 'pic2d/menu/fr/*'   # PNG, to look at
python3 tools/image.py check  build/ie2fr.pak mods/MyLanguage my-language --png build/images/check
python3 tools/image.py apply  build/ie2fr.pak mods/MyLanguage my-language
```

The archive is the path `export` prints (`pic2d/menu/fr/MMQuit.SPF_`), the entry the picture's name (`PADN_01.PAC`):

```json
{"pic2d/menu/fr/MMQuit.SPF_": {"PADN_01.PAC": [
  {"erase": [96, 30, 72, 16], "from": 90},
  {"text": "Quit the game?", "box": [20, 27, 216, 22], "colour": 14, "bold": 1}]}}
```

1 739 of the 1 743 pictures open (`test_ie2_image.py`), the pictures of the story (`pic3d/script/fr`, 256x192
in a texture of 256x256, 16 or 256 colours) included. Seen in the game: the "Retour"
button of the name screen redrawn as "Back" (`test_ie2_image.py`). The PNGs are the game's pictures: keep them
under `build/`. `apply` writes no `mod.ini`: give the mod one (`game = BEEF, BEBF`), or apply the text first with
`ie2_text.py apply`, which writes it.

## Next

- The players' names in `unitbase.dat` (the launcher's editor and `ie2_data.py` change them).
