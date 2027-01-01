# Mods

Each mod is **a folder or a `.zip`** inside the `mods/` folder, next to the game (`ie2.exe`). To add a mod,
just put it there: the launcher shows that folder's mods on the **Mods** page, where each one is turned on, off
and ordered. The game reads the mod's files instead of the original ones, straight from the folder or from inside
the `.zip` (without extracting it); `ie2firestorm.pak` is never changed.

## Your first mod in 5 minutes

A tiny mod that needs no game file: it plays a tone of your own in place of the title screen's music. It shows
the whole path: a folder, its `mod.ini`, a `.zip`, the launcher, a check, and how to take it away.

1. **The folder.** Make a folder `my-first-mod` with this `mod.ini` in it:

   ```ini
   [mod]
   name = My first mod
   version = 1.0
   author = Your name
   description = A tone in place of the title screen's music.
   game = BEEF, BEBF
   ```

   `game` is the code of your cartridge (README's table): `BEEF, BEBF` (FR), `BEEP, BEBP` (EN), `BEEI, BEBI` (IT) or
   `BEES, BEBS` (ES) for *Inazuma Eleven 2*, and `YEEF`, `YEEP`, `YEEI`, `YEES` or `YEEJ` for *Inazuma Eleven*. The
   launcher refuses a mod made for another game.

2. **The music.** Put a WAV file of your own at `my-first-mod/music/TITLE.wav` (the title theme's stream is
   `TITLE`; see **Music** below). Any WAV works; to make one, this writes 10 seconds of a soft 440 Hz tone:

   ```sh
   mkdir -p my-first-mod/music
   python3 -c "import math,struct,wave;w=wave.open('my-first-mod/music/TITLE.wav','wb');w.setnchannels(1);w.setsampwidth(2);w.setframerate(32768);w.writeframes(b''.join(struct.pack('<h',int(4000*math.sin(2*math.pi*440*i/32768))) for i in range(327680)));w.close()"
   ```

3. **The `.zip`.** Zip the folder: on Windows, right-click it, **Send to › Compressed (zipped) folder**; on Linux
   or macOS, `zip -r my-first-mod.zip my-first-mod`. `mod.ini` may sit at the root of the zip or in its single
   folder.

4. **Install it.** In the launcher's **Mods** page, drag `my-first-mod.zip` onto the window, or click
   **Install a mod** (or the « Drop a mod here or click to install it » box) and pick it. A new mod is installed
   turned off: click it, then the **Disabled** button, which becomes **Enabled**.

5. **Check it.** Start the game: the title screen plays your tone. If not, the mod's page in the launcher shows
   its errors, and the game's session log (Settings › Folders › Logs, then `sessions/`) has `[mods]` lines:
   `[mods] my-first-mod.zip v1.0: 0 files, 0 overlays`, then `[mods] my-first-mod.zip: 1 music tracks`.

6. **Take it away.** Turn it off (the same button), or **Uninstall** it: it goes to the Mods page's
   « Uninstalled » list (`mods/.deleted/`), from where it can be put back.

The same steps hold for every kind of mod below: only what goes in the folder changes (`files/` for the game's
files, `hd/` for HD text and textures, `music/` for music). A mod that replaces the game's files carries game data:
share it as patches (**Patches** below, `tools/mod.py patch`).

## What a mod can change

| Can | How |
|---|---|
| Any NitroFS file (`data_iz/...`): text, fonts, images, models, sounds, videos, tables | `files/<path in the game>`, the whole file; its size may change |
| Some rows, texts or entries of a file, new ones included, beside the other mods' changes | `data.json`: see **`data.json`** below |
| A new special technique with its own scene (IE2) | `tools/technique.py`: see [`TECHNIQUES.md`](TECHNIQUES.md) |
| A new map, from a model made in Blender (IE2) | `tools/map.py`: see [`MAPS.md`](MAPS.md) |
| A building of a place taken away or added, a shop with its seller | `tools/place.py`: see [`PLACES.md`](PLACES.md) |
| Overlay data (text and tables kept inside the code, like the menus) | `overlays/ovNNN.bin`, the overlay as it sits in RAM (decompressed) |
| The main program's data: the text of the main menu, the status screen, many messages | `arm9.bin.bps`, only as a patch: see **Main program** below |
| The 3D textures, at a higher resolution | `hd/textures/<name>.png`: see **HD textures** below |
| The music: tracks of the game's sequencer (maps, matches, menus) and streams (title theme, jingles) | `music/<track>.wav`: see **Music** below |
| The same, only the difference | `files/<path>.bps` or `overlays/ovNNN.bin.bps`: a BPS patch over the original file (see **Patches** below) |

| Cannot (for now) | Why |
|---|---|
| The game's code (main program, overlay code) by its bytes | the code was recompiled for the PC; changing its bytes would have no effect. The game checks this and refuses the mod. To change the code, write a **native mod** instead: [`NATIVE-MODS.md`](../mods/NATIVE-MODS.md) |
| Overlay 97 (IE2) | it is the copy protection (DS Protect), encrypted in the ROM (`NTR_PROTECTED_OVERLAY`, `game_<game>.h`) |
| The ARM7, the banner and the header | the ARM7 is reimplemented on the PC; the others are not read by the game |

## Layout

```
ie2.exe
mods/
  bigger-fonts.zip                       a mod as a .zip (same content as the folder below)
  my-translation/                        a mod as a folder
    mod.ini
    files/
      data_iz/logic/CapsuleComment.dat   replaces /data_iz/logic/CapsuleComment.dat
      data_iz/font/FONT12.NFTR.bps       patch over the original /data_iz/font/FONT12.NFTR
    overlays/
      ov022.bin                          the whole overlay 22, decompressed
      ov023.bin.bps                      patch over the decompressed overlay 23
    data.json                            changes row by row, that add up with the other mods'
    data/                                the files data.json names
    arm9.bin.bps                         patch over the decompressed main program (data only)
    letters.txt                          the letters its fonts draw in the place of the game's
    hd/
      fonts.json                         HD text: the TrueType fonts the mod offers
      MyFont.ttf                         the font (under a free licence)
      OFL.txt                            its licence
      textures/64x32_0123456789abcdef.png  HD texture: a picture of the game, larger
    music/
      M207.wav                           plays in place of the game's track M207
    settings.json                        the mod's options (Settings → Mods)
```

`mod.ini`:

```ini
[mod]
name = My translation
version = 1.0
author = Your name
description = What the mod does, in a sentence or two.
game = BEEF
```

Only `game` is checked: if present, it lists the game codes the mod is made for, separated by commas (`BEEF` for
IE2 Tempête de Feu, `BEBF` for Tempête de Glace, `BEEF, BEBF` for both). The game turns off a mod made for another
version, and says so in its log. The two versions share their text and tables, so the mods made by the tools have
`game = BEEF, BEBF`. The rest shows in the launcher. A
translation mod made by `tools/ie2_text.py apply --language <language>` also has `type = translation` and
`language = <language>`, and the launcher offers it as a language ([`IE2-TEXT.md`](IE2-TEXT.md)). The name of the folder or of the `.zip`
identifies the mod and cannot have a comma. Files next to `mod.ini` (a readme, a picture) are ignored.

**A mod as a `.zip`.** The zip has the same content as the folder: `mod.ini` at the root of the zip or inside one
folder (what `tools/mod.py pack` makes and what Windows does when it "Compresses" a folder); what sits beside that
folder (a readme, the `__MACOSX` folder a Mac adds) is ignored. One mod per zip. "Deflate"
compression or none; password-protected zips and zip64 (above 4 GB) are not accepted. Compressed files are
decompressed in memory as soon as the game opens, in the background (tens of megabytes take less than 1 s); a
folder mod is read straight from disk. To make and test a mod, the folder is handier; to distribute it,
the `.zip`.

**Order.** The mods turned on are in `ie2firestorm.ini`, in the order of the launcher's list:

```ini
[mods]
enabled = my-translation, bigger-fonts.zip
```

When two mods replace the same file (or the same overlay), the later one wins, and the launcher shows a warning on
the other. For tests without touching `ie2firestorm.ini`, the variable `NTR_MODS=folder1,mod2.zip` takes priority.

**Overlays.** The file is the whole overlay, as the game puts it in RAM. Only the bytes outside the code may
change: the game compares the mod with the original overlay in the ranges the recompiled code depends on
(function bodies, literal pools and jump tables, recorded by `ntr-recomp` in `registry.cpp`) and refuses the mod
if any byte there changed, saying the address. An overlay smaller than the original is completed with the
original bytes; a larger one grows the overlay's space (up to 64 KiB more).

**Main program.** Some texts are only in the game's main program (the ARM9 binary): the main menu (players,
techniques, inventory...), the status screen, many messages. `arm9.bin.bps`, next to `mod.ini`, changes them: a BPS
patch over the main program decompressed. To make one:

```sh
python3 tools/mod.py unpack ie2firestorm.pak build/original --only none --arm9   # build/original/arm9.bin
# copy arm9.bin next to mod.ini, change its texts, then:
python3 tools/mod.py patch mods/my-translation ie2firestorm.pak                  # arm9.bin.bps, without arm9.bin
```

- Only as a patch: a whole `arm9.bin` is the game's own program. The game and `tools/mod.py check` refuse a mod that
  has one, and `tools/mod.py pack` does not zip it.
- Only the data, and the size stays the same: a text fits in its place, or goes where there is room, with the
  pointers to it changed. The game refuses the mod, saying the address, if the patch changes the first 4 KiB (the
  start code), a function, the address of a function in a table, or what follows the program (the ITCM's code, the DTCM).
- One patch is for **one cartridge**: the main programs of Firestorm and Blizzard differ by a few bytes, so a mod with
  `arm9.bin.bps` is made for each, with its own `game =`. On another version, the mod is off and the log says why.
- When two mods have one, the later one wins, whole; the launcher shows the conflict.
- Online, a mod with an `arm9.bin.bps` is left out, like every mod that changes the game. Versions of the game before this feature ignore the file.

**Patches.** A `<path>.bps` file in place of the whole file is a [BPS](https://www.romhacking.net/documents/746/)
patch (the format of beat and Floating IPS) applied over the game's original file; for an overlay, over it
decompressed. The mod carries only what changed (translated text, edited pixels), not the game's data: it is the
format for distributing a mod. The patch checks the CRC-32 of the original, of the result and of itself; a patch
made for another file, or damaged, gives an error and leaves the mod out. The file's size may change.

In one mod, a path has either the whole file or the patch, not both. The patch is always over the game's
original, never over another mod's file (the last mod in the list that replaces the file wins, as always).

The patches are applied when the game opens, in the background, like the compressed files of a `.zip`: hundreds
of patched files cost about 0.1 s more at start.

**Letters drawn over the game's.** A translation often draws its letters in the place of some the game has: `ą` where the
fonts have `à`. The game's own letters then look right, but text written in another font (« Game font: Barlow », our
screens, Discord) still says `à`. `letters.txt`, next to `mod.ini` and in UTF-8, tells what each one shows, a line each:

```
# the game's letter = the letter drawn in its place
à = ą
è = ę
ê = ć
```

Without the file, a letter whose drawing changed keeps the mod's own drawing with « Barlow », smoothed, in the middle of the
other text. A font drawn again from A to Z is taken for the same letters in another style.

**Mod options.** A `settings.json` next to `mod.ini` lists what the player can choose in the mod. The options show
in the game's pause menu (the Esc key), Settings → **Mods**: the list of the mods that have options and, when one is
opened, its submenu, with a dropdown per option (the launcher's Mods page says they are there). The submenu only
works with the mod on. The choice goes to `ie2firestorm.ini`, under
`[mod_settings]`, by the mod's id (its folder in `mods/`, without `.zip`), so it also holds for the mod's new
versions and a new `name`. Versions before 0.1.32 stored it by the `name` in `mod.ini`: the game still reads such a
choice, under the current `name` or one listed in `former_names = Old name | Older name` in `mod.ini`, and moves it
under the id:

```json
{"settings": [{
  "id": "hd_font",
  "label": {"en": "Text font (HD)", "fr": "Police du texte (HD)", "it": "Carattere del testo (HD)"},
  "hint": {"en": "...", "fr": "..."},
  "default": "default",
  "options": [{"id": "default", "label": {"en": "Default", "fr": "Par défaut"}},
              {"id": "my-font", "label": "My Font"}]
}]}
```

```ini
[mod_settings]
my-translation / hd_font = my-font
```

A label or hint is a text (any language) or `{"en": ..., "fr": ..., "it": ..., "ja": ..., "es": ..., "de": ...}` (the interface's language,
else English). `mod.ini`'s `name` and `description` have one language only. What an option does is up to the port;
there is one today: `hd_font`, the font of the HD text (below), with `default` for the game's own letters, left
exactly as the game draws them (no HD font is used).

**HD text.** With the 3D resolution above 1×, the port can draw the game's letters again at the high resolution with
a TrueType font of the mod. `hd/fonts.json` lists the fonts the mod offers, each with the file for each font of the
game (`FONT12`, `FONT12T`, `FONT8`, `RUBI8`) and the Unicode character of each of its glyphs, in the order of the
glyphs of the font the mod gives the game (0: none):

```json
{
  "my-font": {"name": "My Font", "fonts": {
    "FONT12": {"file": "hd/MyFont.ttf", "codepoints": [32, 33, 34, 0, 65, ...]},
    "FONT8": {"file": "hd/MyFont.ttf", "codepoints": [...]}
  }}
}
```

The `hd_font` option of `settings.json` picks one of them by id (`default`: none, the game's own pixels stay);
without the option, the first one is used. In the pause menu the change applies at once. `tools/hd_text.py` makes such a mod
from the game's fonts, with two free fonts (it came with IE2 up to 0.1.64, as « Texte HD »). Each HD letter is fitted into the letter of the game's
font, to the height and center of its ink (narrowed when wider), so the text stays in the same place with the same
spacing; a letter the TrueType font does not have (kana, kanji) stays as the game draws it. It covers the text on
both screens, in BGs and sprites (2D) and in the textures of the 3D menus. The last mod of the list that draws a
font of the game wins. The font goes with the mod: use one under a free licence (OFL) and put the licence in `hd/`.

The names of the special moves shown over the 3D cut-in of a match (« Pluie de météores ») are not text: the game
shows a picture per technique, `data_iz/pic3d/script/<lang>/mbv_c.pkb` (entry `mbv_c<n>.pac_`, n the technique's
record in `data_iz/logic/<lang>/command.dat`; in IE1 each entry is a file of that folder). With the 3D resolution
above 1×, the port recognises these pictures in the 3D textures by their texels and draws each again from the
technique's name in `command.STR` (as a mod leaves it) with the mod's `FONT12`, or with the port's own font (Kanit
Black Italic) with the new interface and no mod gives one: the outline color and thickness and the fill colors of the game's picture, in the same box. A name that
`command.STR` cuts short (« Tramp. du tonnerre ») is written whole in French, and keeps the game's picture in the
other languages; so does a name with a character the font lacks. A texture pack's picture of the same texture wins.
`NTR_HD_TEXT=0` gives the game's pictures back. Seen in French IE1 and French Firestorm.

**HD textures.** With the 3D resolution above 1×, a mod can draw the textures of the 3D (the field, the
players, the 3D menus) with larger pictures. The engine names each texture by its size and a hash of its
pixels, `<w>x<h>_<16 hex digits>`, the same wherever the game puts it in VRAM. To get the names, play with
`NTR_TEXTURE_DUMP=<folder>` and a 3D resolution of 2 or more: each texture the game draws is written there once,
as `<name>.png`. The mod gives `hd/textures/<name>.png`, the same picture 1, 2, 4, 8 or 16 times larger
(same proportions; any other size is refused, with a `[hd]` line in the log), with the same transparency (alpha
0: see-through). The game samples it in place of the original, with the same wrap and flip, so it lines up
exactly. The pictures are read in the background: the game's texture shows for the few frames before its picture is ready. A texture with HD letters (above) and an HD picture shows the picture. Several mods: the last of the
list that has a name wins.

```sh
NTR_TEXTURE_DUMP=dump NTR_3D_SCALE=2 ./ie2                   # play the scenes to change
python3 tools/hd_textures.py upscale dump mods/MyTextures --scale 4   # a mod with each texture 4x, pixel by pixel
python3 tools/hd_textures.py check mods/MyTextures             # names and sizes the engine would refuse
```

Then redraw the pictures of `mods/MyTextures/hd/textures/`, or run them through an upscaler, keeping the names.
A picture whose colours change with the palette (the same texels, another palette) gets another name: the
hash is taken over the colours. The dump is the game's pictures: keep it, and a pack made from it, to
yourself unless the pictures are your own work. Only the 3D textures for now: the 2D (BGs, sprites) keeps the
game's pictures.

**Music.** A mod can replace a music track of the game with a WAV file of its own: `music/<track>.wav`, where
`<track>` is the game's name for it (`M207`; in Inazuma Eleven 1, `M01`...; upper or lower case). `python3 tools/ie2_music.py list
ie2firestorm.pak` (or the `.nds`) lists them all from your game, with the title the game's music player gives
each (`M206  sequence  La maison de Mark - Un serment sincère`) and, for the streams, their length and loop. To
see which one plays where, play with `NTR_LOG_MUSIC=1`:
the log (`logs/sessions/`) gets a `[music] m207: music track` line each time a new track starts (and
`sound bank` lines for the sound effects, which cannot be replaced this way). The WAV may be PCM 8, 16, 24 or
32 bits or 32-bit float, mono or stereo, at any rate; it is resampled once, in the background, to the rate of the
DS mixer (32728 Hz), so the first notes may be missed for a fraction of a second on a slow PC. It loops: from the
loop of its `smpl` chunk (the loop points most audio editors write, as "loop markers" or "sampler loop"), or else
the whole file. How it plays:

- the game's track is muted note by note: the sound effects, the voices and the other tracks go on as before;
- the WAV starts with the track's first note and plays at its own level, times the game's master volume: master
  it to the loudness of the game's mix (an average around -18 dBFS RMS), as it adds up with the sound effects
  and the mix is clipped, as on the DS;
- it fades out half a second long, one second after the track's last note (the game stops or changes music),
  and resumes where it was if the track plays again within the next 3 seconds; after that it starts over;
- it does not follow the game's own fades (a scene that lowers the music keeps the WAV at full level), nor its
  tempo changes; a savestate loaded restarts it at the track's next note.

Streams work the same way, by file name: the `.SAD` files of `data_iz/sound/fr/` (`TITLE.SAD`, the title
theme: `music/TITLE.wav`; the jingles `J01`...; `a2m02`...; also the videos' sound `op00` and the voices
`V0101A01`...), logged as `[music] title: stream` with `NTR_LOG_MUSIC=1`. The WAV starts when the game starts
the stream, loops only if the game's stream loops (then on its `smpl` loop, or the whole file), and fades out
in an eighth of a second when the game stops the stream. Replacing the `.SAD` file itself
(`files/data_iz/sound/fr/TITLE.SAD`, in the game's format) also works. The WAV must be music you may distribute (your own, or under a licence that allows it): the game's
own music cannot go in a mod. Several mods: the last of the list that has a track wins.

The names are the same in every cartridge that has the track: IE2 Fire and IE2 Ice have the same sound files,
byte for byte (French and European cartridges alike), so a music mod made with one plays the same in the other;
their title voices and opening themes are the same files too (the opening videos differ, but carry no sound).
IE1 has fewer tracks (`M01`...`M05`, `P02`, `P07`, `E08`, `E09`, `PB01`, `SR_001` sequences, and streams of its
own: the voices `01_1`..., the videos' sound `am0101`...) and no music player, so no titles. `python3 tools/ie2_music.py list` works
on an IE1 cartridge too, and `python3 tools/ie2_music.py compare a.nds b.nds` lists the tracks only one of two
cartridges has and those whose data differ (`J01`, `TITLE`, `op00`... are other recordings in IE1 and IE2).

**A mod with an error** is left out entirely (the game opens without it). Files with a path the game does not have
are ignored, with a warning. Errors and warnings show on the Mods page and in the session log in `logs/sessions/`
(`[mods]` lines).

**Savestates** keep which mods were in use: a slot saved with other mods (or with another version of one of the
mod's files) does not open, because the game had already read the old files. Each set of mods that changes the
game's files has its own slots (`savestates/mods-<fingerprint>/`, with a `mods.txt` naming the mods), so they come
back when the same mods are on again. The fingerprint follows what the game reads: each replaced file and overlay
with the CRC-32 of its content, not the order of the list, the folder names or the file dates (a mod saved again
with the same bytes, or put back under another name, keeps its slots). Mods that only bring HD fonts, textures or
music use the slots of the game without mods. The pause menu names the mods the slots go with.

## `data.json`: changes that add up

The game keeps all its players, techniques, items or scenes in a few files. A mod that replaces one of them whole undoes
what the mods before it did there. With `data.json`, beside `mod.ini`, a mod says only which rows, texts or entries are
its own, and the game puts every mod's together when it starts, after the whole files and the patches, in the order of
the list. Prefer it to `files/` for tables, texts and packs.

```json
{
  "format": 2,
  "tables": {
    "data_iz/logic/@/command.dat": {
      "size": 28,
      "rows": { "344": { "copy": 143, "set": { "0x04:u16": 40, "0x18:u32": 193440 } } }
    }
  },
  "texts": {
    "data_iz/logic/@/command.STR": { "1004": "Tornade de givre" }
  },
  "packs": {
    "data_iz/script/act": { "193440": { "copy": 100020, "patch": "data/script.bps" } },
    "data_iz/pic3d/script/@/mbv_c": { "mbv_c344.pac_": { "file": "data/title.pac" } }
  }
}
```

`@` in a path is the language folder of the cartridge played (`fr`, `en`, `it`, `es`).

- **`tables`**: files made of rows of the same `size` (`start`: bytes before the first one, 0 by default). A row is
  named by its number, from 0. `copy` starts it from a row of the cartridge; `set` then writes fields: the place in the row, a
  colon and the type (`u8`, `s8`, `u16`, `s16`, `u32`, `s32`, or `hex` for bytes: `"0x10:hex": "0a ff"`). A row past
  the end makes the file longer.
- **`texts`**: files of texts that start every 32 bytes (`.STR`). A text is named by its line. It has the room up to the next
  one: 31 letters a line. A new line past the end makes the file longer.
- **`packs`**: `.pkh` and `.pkb` pairs, named without the ending. An entry is named by its number, or by its file name in the
  packs the game searches by name. `file` is a file of the mod; `copy` an entry of the cartridge, with `patch` a BPS patch
  over it (over what it unpacks to: the game's entries are often compressed, which is done for you). New entries go in
  their place in the index.

`copy` always reads the cartridge's own row or entry, never another mod's. Two mods only clash over the same
field, the same text or the same entry: the later one wins and the log says so. A change that does not fit
the game (no such row to copy, a value too large) turns off the whole `data.json` of that mod, with the reason in the log and in
`--check-mods`; its other files stay on. Like any change of the game's files, it is off online.

## Tools

### Launcher (Mods page)

The launcher, IE Recomp (the [ie-recomp](https://github.com/NassCT/ie-recomp) repository), lists the mods of the
`mods/` folder, adds them (« Install a mod »: a `.zip` or a folder, also by dragging it onto the window; a new mod
starts turned off), turns them on and off, orders them and uninstalls them (set aside in `mods/.deleted/`, put back
from « Uninstalled »). The mods that come with the game (below) can be turned off, not uninstalled. Example:
**Your first mod in 5 minutes**, at the top.

The game itself does the check with `ie2 --check-mods` (one line per mod and per problem).

### `tools/mod.py` (Python 3.12+)

```sh
# empty folder with the mod.ini
python3 tools/mod.py new mods/my-translation --name "My translation" --author "Me"

# original files to edit (the retail can be ie2firestorm.pak or the .nds)
python3 tools/mod.py unpack ie2firestorm.pak build/original --only 'data_iz/logic/*'
python3 tools/mod.py unpack ie2firestorm.pak build/original --overlays --arm9

# mod from a modified dump; --patch: only .bps patches
python3 tools/mod.py from-dump ie2firestorm.pak hack.nds mods/hack --name "Hack" --patch

# the mod's whole files become patches (a file equal to the original goes, with its patch)
python3 tools/mod.py patch mods/hack ie2firestorm.pak

# copy of the mod with the patches applied (whole files), to edit
python3 tools/mod.py expand mods/hack ie2firestorm.pak build/hack

# looks for problems (paths that do not exist, overlays with changed code); folder or .zip
python3 tools/mod.py check mods/my-translation ie2firestorm.pak

# .zip to distribute (just put it in the mods/ folder)
python3 tools/mod.py pack mods/my-translation
```

The Python `check` uses ds-decomp's function sizes (`config/ie2fr/dsd`, by the game code of the image); the check that counts is the game's,
which uses exactly what the recompiler used.

### Finding which file to change

The session log (`logs/sessions/<date and time>.log`) records every file the game opens, with the frame number and
the time:

```
  12345 14:03:12| [fs] open /data_iz/logic/CapsuleComment.dat
```

Play up to the scene you care about, press **F8** (marks the moment in the log) and look at the last files opened.
A file that a mod or a loose file replaces is logged with where it comes from: `[fs] open … from mod:<folder>` or
`from files:<path>`.

### Loose files (quick tries)

While you work on a file, skip the mod folder: start the game with `NTR_GAME_FILES=<folder>`, and every file of
that folder (`data_iz/...`, the same paths as `files/` in a mod, any case) replaces the game's, after the mods
turned on. No `mod.ini`, no patch, nothing to turn on; a file the game does not have is named in the log
(`[files] … is not in the game (ignored)`). Change the file, start the game again. When it is right, put it in a mod.

## Workflow

1. `tools/mod.py unpack` to get the originals; edit them with the format's tools.
2. Put only the changed files in `mods/<your-mod>/files/` (same path as in the game).
3. Turn the mod on in the launcher and open the game. Nothing needs recompiling: the mod is read when the game
   opens.
4. Check the Mods page (or the session log) if something does not show.
5. `tools/mod.py patch` to turn the whole files into patches and `tools/mod.py pack` (or "Compress" on Windows) to
   make the `.zip` players put in the `mods/` folder.

**Distribution.** A mod with whole files carries game data (the modified original file); with patches, only what
changed. Distribute mods as patches. `tools/mod.py from-dump` without `--patch` makes whole files, for use on
your own PC.

## Mods that come with the game

None (owner's decision, 2026-12-25): the game's own letters are sharp without a mod, and the launcher's Mods page
starts empty, with the Randomizer beside it. « Texte HD », which came with IE2 up to 0.1.64, is set aside by the
launcher. The machinery stays: a mod in `config/<game>/mods/<name>/` would go in the kit (`tools/release.py`).

## Planned kinds of mod

What file replacement can already do, and what is still missing in the port for each kind:

| Kind | Today | Missing |
|---|---|---|
| **Translation** | yes: IE2's text as JSON and back into a mod with `tools/ie2_text.py`, the menus' pictures with `tools/image.py` ([`IE2-TEXT.md`](IE2-TEXT.md)). A ready-made translation as a `.nds` becomes a mod through `tools/mod.py from-dump --patch` and runs the same as the translated dump | videos (`.mods`; today only the subtitles) |
| **Sprite and image replacement** | yes, by replacing the file (`data_iz/pic2d`, `obj2d`, `spr`, `face2d`, `pic3d`) in the game's format | document the formats and have PNG converters |
| **High-resolution textures (upscaling)** | yes for the 3D: packs by hash (`hd/textures/`, **HD textures** above), with `NTR_TEXTURE_DUMP` and `tools/hd_textures.py` | the same for the 2D composition (BGs, sprites) |
| **Music replacement** | yes: WAV files by track or stream name (`music/`, **Music** above) | following the game's own fades and tempo |
| **Randomizer** | yes: `tools/ie_randomizer.py` makes a data mod from a seed and options (techniques, opponents, formations, kits, shops, recruitment), IE2 and IE1 ([`RANDOMIZER.md`](RANDOMIZER.md)) | its page in the launcher (Mods › Randomizer), recruitment by place |
| **Technique manager (Mini Hack style)** | partly: players (names, position, element, FP, TP, stats, techniques) and techniques (type, TP, power, element) as JSON and back into a mod with `tools/ie2_data.py` ([`IE2-DATA.md`](IE2-DATA.md)); a new technique with its own scene with `tools/technique.py` ([`TECHNIQUES.md`](TECHNIQUES.md)) | the fields not yet understood, and an editor with a window |

Next infrastructure steps, in order:

1. ~~Per-file patches~~ (done: `.bps`, see **Patches** in Layout).
2. **Documented formats** and converters in `tools/`: IE2's text, data and menu pictures done (`ie2_text.py`,
   `ie2_data.py`, `image.py`) and its fonts (`ntr/letters.py` adds letters); video is missing.
3. ~~**Texture packs** for upscaling~~ (done for the 3D: **HD textures**).
4. ~~**Techniques** with their own scene~~ (done for IE2: [`TECHNIQUES.md`](TECHNIQUES.md)).
5. Mods that change behaviour (C++ hooks called by the recompiled code), in the long run.

## How it works inside

`runtime/src/mods.cpp`: on opening, the game reads the mods turned on, resolves each path through the NitroFS FNT
and hands each file to the game's file layer (`runtime/src/game_files.h`: `game_file_find`, `game_file_replace`,
`game_file_read`...), which places the files at ROM addresses after the end of the image and points a copy of the
FAT at them; for overlays, a copy of the overlay table marks them as not compressed (`rom_override` in `rom.cpp`).
`data.json` comes next (`runtime/src/mod_data.h`), over the files as they are at that point.
The main program is not a file of the game's: `runtime/src/mod_program.cpp` applies `arm9.bin.bps`, checks what it
changes, and `boot.cpp` puts the result in RAM in place of the cartridge's; the cartridge image and its header are
unchanged. The loose files of `NTR_GAME_FILES` go through the same layer, after the mods. The game reads the mod's files through the usual paths, without knowing they came from outside.
Folders and zips go through `ModPackage` (`runtime/src/package.cpp`, with its own zip reader and inflate, checked
by CRC-32). BPS patches are applied by `bps_apply` (same file) over the original bytes of `ie2firestorm.pak`;
`tools/ntr/bps.py` makes and applies the same patches in Python. The files of a folder and the ones stored
uncompressed in a zip are memory-mapped; compressed ones are decompressed by a background thread, or on the spot if
the game asks for one before it.

Music (`music/`) is not part of the cartridge: the sound driver (`runtime/src/arm7_sound.cpp`) tells which track
each channel plays by the wave bank (`swdl`, with its sequence `smdl` just before it, as the game loads them from
`sound.pkb`) that holds the channel's sample in RAM, mutes the channels of a replaced track and mixes the WAV in their
place; a stream is told by the `.SAD` file the game opened last (`FS_OpenFileEx`, `hle.cpp`, which also reads its loop
flag) and the two looped PCM16 channels it then plays its ring buffer on. `runtime/src/mod_music.cpp` reads and
resamples the WAV.
