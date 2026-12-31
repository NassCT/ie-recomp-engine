# Native music and sound effects (roadmap 4.9, step 4 of the native port)

`[audio] native_sound = true` (pause menu › Sound › "Native sound (test)"; off by default) plays
IE1 and IE2's **music tracks** and **sound effects** with the port's own sequencer and mixer
instead of the DS sound channels. Voices, the streamed jingles and the videos' sound (`.SAD`
files) stay on the emulated channels. `[audio] native_reverb` adds a light room reverb to the
music.

## How the games play music

Neither game uses the NitroSDK sequencer (SSEQ/SBNK/SWAR). Both link the **DSE** sound driver of
their middleware, which runs on the ARM9 next to the game and programs the 16 DS channels note by
note through `SND_SetupChannelPcm`, `SND_SetChannelVolume`, `SND_SetChannelPan`... A track is:

- a sequence, `smdl` (`M206.SMD`): tracks of events (notes, pauses, octave, program, volume,
  expression, pan, pitch bend, tempo, loop point);
- a wave bank, `swdl` (`M206.SWD`): samples (IMA-ADPCM, PCM8, PCM16), programs, key splits and
  their envelopes.

Both are stored in `data_iz/sound/<language>/sound.pkb` (IE2) or `sound.pb` (IE1) and loaded by the
game into main RAM. The layouts are written down at the top of `runtime/src/native_sound.cpp`.

Driver functions found in IE2 (`BEEF`) for the record (no hook is needed, see below):
`0x020476f8` programs the DS channels of the driver's voices (the only caller of
`SND_SetupChannelPcm`/`SetChannelTimer`/`SetChannelPan` besides the SDK), `0x02043b34` is the
driver's tick (run by SND alarm 0, every `0x1474` OS ticks: 100.01 Hz), `0x020479f8` starts an
envelope slide from the duration tables at `0x020aeefc` (milliseconds, times the multiplier) and
`0x020aeffc` (milliseconds, multiplier 0). The streams (`.SAD`) are played by `0x0203118c`
and its neighbours.

## What the engine does

`runtime/src/native_sound.cpp` reads both formats and plays a sequence with its bank **exactly as
the driver does**: the same whole-number arithmetic on the same 100 Hz ticks (events, held notes,
slides, envelopes, LFOs, the 16 voices and who gives way to whom), down to the timer, volume and
panning of each DS channel. The samples are then mixed in floating point, with 8-tap
band-limited interpolation, at any rate (the engine mixes at the DS mixer's 32 728 Hz; the
listening tool renders 48 kHz), volumes gliding over 4 ms instead of stepping every 10 ms, and an
optional reverb on the music.

`runtime/src/arm7_sound.cpp` gives each sequence the driver starts, music or sound effect, a native
player, and mutes the channels it covers. No function is hooked and no address is written
down: the driver's data in main RAM is found by the tag of its sound effect players, and each
channel's voice there says which player it belongs to. The layout is written down in the file
("native music and sound effects").

- **The start**: when the driver starts a channel for a sequence that has no native player yet, one
  is made from the sequence and bank in main RAM, at its first note, in that very tick. If the
  sequence is already further on (the option was just switched on), the native player is put
  where the driver is, and the notes of that moment stay on their channels.
- **The game's requests**, read after each of the driver's ticks: volume (fades included), panning,
  pitch and **tempo rate** of the sequence, suspension and resumption, and the end.
- **Sixteen voices for everybody**: music and sound effects share the 16 voices, by priority. Each native
  player knows how important the others' voices are, so that a note finds the same voice the driver
  finds, or none. When the driver gives a channel to another sequence (or to a stream), the
  native sound it played ends.
- **In step**: once a frame the driver's tick count is compared; a native player more than 3 ticks off for
  3 frames is put where the driver is. It did not happen in the runs below.
- **Savestates and rewind**: the players are saved whole (section `NSND`) and go on to the sample
  (`test_ie2_native_music_state.py`, `test_ie2_native_sfx_state.py`).
- **Whatever cannot be followed is heard on its channel**, as without the option: a bank or a sequence that
  cannot be read, no bank, a stream (`.SAD`), a cartridge whose driver is not found. A music mod's
  WAV wins over the native music.

Volume, mute, mute in the background, fast forward and rewind act on the engine's final mix, which
the native players are part of: they do not know about them.

### The driver's rules

Read in its code (IE2 `BEEF`, `0x02042994`-`0x02048258`); IE1 has the same code `0x274` lower.

- **Ticks**: an SND alarm every `0x1474` OS ticks, 100.01 Hz. Each adds ticks per quarter note
  (rounded down to 8) x 10 000 to a counter; while it is over a quarter note in microseconds,
  60 000 000 / (tempo x rate / 256), one is taken off for one tick of the sequence.
- **Pitch**: (key + transpose + coarse tune) x 256 + fine tune (unsigned), plus the bend, the slides and the
  LFO. The rate is 16 364 x 2^(n / 3072), a whole number, shifted to the octave (key 60: 32 728 Hz,
  whatever the sample's own rate), and the timer 16 756 991 divided by it. The sample's root key,
  rate and tunings are not used.
- **Volume**: velocity x program x split / 127^2; track volume x expression x group / 127^2; the
  product of both and of the envelope (0-127) / 8032, squared, / 512: 0-127, cut down at each step.
- **Panning**: split - 64 + track + group - 64, 0-127. The program's panning is not used.
- **Envelopes**: always on, whatever the split says; durations from the two tables, over 10 ms.
- **Notes**: a key played again first releases the one held. A split's key group (`kgrp`) limits its
  voices per channel and gives the range of voices and the priority; a new note takes the first
  free voice, else the least important one that is less important than itself, else it is not played.
- **The end of a track** (`0x98` without a loop) stops its channel's voices at once; `0x95` waits
  until they are silent, looking again every so many ticks.
- **The bank** of a sequence is the loaded one with the id its events name (`0xA8`-`0xAA`; the bank's is
  at +0x0E).

### LFOs

52 programs of IE2's music banks (37 volume, 15 pan), 34 entries in IE1's, and one pitch LFO
(M213). Each program has 4 entries of 16 bytes after its header; the driver copies them to the
track at each program change (`0x020467e0`) and sets those switched on up for each new voice
(`0x02047d54`); `0x02047f98` runs them at each driver tick, before the channels are programmed;
the 8 shapes are `0x02048060`-`0x02048258`:

| field | meaning |
|---|---|
| +1 | mode: 0 off; 1 on, after its delay, fading in (all of the music); 2-3 scaled by the track's modulation |
| +2 | destination: 1 pitch (1/256 semitone), 2 volume, 3 pan |
| +3 | shape: 0-1 square (0/+a, -a/+a), 2 triangle from 0 to the amplitude and back, 3 triangle around 0 (half a period up first), 4-5 saw, 6-7 random |
| +4 | amplitude, signed 32-bit (the tremolos are negative: they lower the volume) |
| +8 | period in ms (P ticks = ms / 10; the triangles take P ticks each way) |
| +0x0A, +0x0C | delay and fade-in in ms |

Each tick adds `(value >> 8) * fade_level >> 16` to the voice's pitch, volume or pan word; the volume
and the pan take it `>> 6`.

## Sound effects

A sound effect is one entry of a `sedl` file, played with the wave bank (`swdl`) of the same name
that the game loads right after it: `SY_000`/`SY_001` (system and menu sounds), `2D_xxx` (the 2D
screens, 79 files in IE2) and `3D_xxx` (a scene's sounds, 306 files; the match's kicks, the
techniques' cut-ins). 1 710 entries in the two games' French packs, all with 48 ticks per quarter
note, 1 to 4 tracks, the same events as the music (mostly a program, a volume, a one-shot note
of duration `0xFFFFFF` and `0x95`, which waits for it to end).

```
sedl file: header (id +0x0E: 0x0A00 SY, 0x1400 2D, 0x1E00 3D), entry count u16 at +0x30,
           u16 offsets of the entries from +0x40
entry:     +0x02 ticks per quarter note, +0x06 track count, +0x19 volume class, +0x1A..+0x1C
           priorities (0x02043630 takes a player with them); then "trk " chunks (their +8 is
           their alignment) up to "eoc "
```

The driver has 4 sound effect players: blocks tagged `eseq` on the heap (IE2 `BEEF`, from
`0x020fa1e8` + 0x66C). `0x02043168` is the game's "play this sound" (r0: the id, the file's id in
the low half and the entry's index in the high half; then options, read by `0x020423b8`: a tempo
rate, a pitch, a volume and a pan, each with a slide time). A player keeps (offsets from the data,
after the 16-byte tag):

| offset | |
|---|---|
| +0x04 | playing (0 once its tracks have ended or the game stopped it) |
| +0x0F | track count |
| +0x1C, +0x20, +0x24 | the `sedl` file, the entry, the channel group |
| +0x28 | the id |
| +0x30 | the driver's tick count when it started: a new start of the same sound differs |
| +0x3C, +0x40, +0x44 | the sequence's counter, what a driver tick adds (ticks per quarter note x 10 000) and a quarter note in microseconds |
| +0xA8 | the tracks, 0x5C bytes each: +0x18 the first event, +0x1C the next one |

and the channel group: +0x04 the pitch asked for, +0x07 the pan, +0x08 the volume (the game's
volume, times the volume class's, over 127).

## Measured

### Every sequence, against the driver itself

`tools/tests/dse_reference.py` runs the driver's own ARM9 code, from your cartridge, in a CPU
emulator: its start, its loading of a bank and a sequence, its "play", then its ticks. What it asks
of the DS channels is compared with the native player's 16 channels, at every tick: sample,
timer, volume and panning.

| French cartridges | compared | identical at every tick | key-ons (driver = native) | channel ticks compared | different |
|---|---|---|---|---|---|
| IE2 music, 60 s each | 47 | **47** | 41 313 | 2 755 413 | 0 |
| IE1 music, 60 s each | 28 | **28** | 28 966 | 1 499 853 | 0 |
| IE2 sound effects | 747 | **747** | 6 042 | 516 795 | 0 |
| IE1 sound effects | 963 | **963** | 6 434 | 521 715 | 0 |

The driver plays one sequence at a time there, on free voices, with no game asking for anything. The
3 effects without a note in each game (`3D_3320` 1 and 2, `3D_0890` 1) are silent on both sides.

The sound, against the same channels played as the DS plays them (each sample held):

| | loudness, median (range) | loudness envelope (50 ms), lowest | 60 Hz-4 kHz, median | 8-14 kHz, median |
|---|---|---|---|---|
| IE2 music | +0.02 dB (-0.01 to +0.04) | 1.000 | +0.02 dB | -0.3 dB |
| IE1 music | +0.02 dB (-0.01 to +0.04) | 1.000 | +0.02 dB | 0.0 dB |
| IE2 sound effects | 0.00 dB (-0.25 to +0.15) | 0.999 | 0.0 dB | 0.0 dB |
| IE1 sound effects | 0.00 dB (-0.25 to +0.15) | 0.999 | 0.0 dB | -0.2 dB |

What is left is the interpolation: the DS holds each sample until the next, which adds a grain of images
above (and, for samples played far above their rate, noise below). It is removed here. Files with
a band more than 1.5 dB from the held sound, all others being closer:

- IE2 music, 12 of 47: `E02`, `E201`, `E203`, `E206`, `E207`, `E208`, `E209`, `E211`, `M207` (-1.5 to -4.1 dB above
  8 kHz), `SR_000_D`, `SR_003`, `SR_105`. IE1 music, 3 of 28: the same three `SR_`.
- IE2 sound effects, 67 of 747; IE1, 193 of 963: mostly the menu's (`SY_000`, `SY_001`) and the crowd and
  ball sounds each stadium file repeats (`3D_000` and `3D_003_*`, entries 300 and 301). Up to -14 dB above
  8 kHz, never more than 0.25 dB in loudness.

With the native samples held too (`--hold`), no music track is an outlier any more and every
band above 1 kHz of every effect is within 0.4 dB: 16 short effects in IE2 and 18 in IE1 keep a difference
of 2 to 8 dB in a band under 1 kHz where they have next to nothing (`SY_000`, `SY_001`, `2D_115:715`,
`2D_000:123`), from the volume gliding over 4 ms.

What the game asks of a sequence was checked the same way: tempo rate 384/256, pitch +300, volume 90,
panning 30 on 121 effects, and 200/256, -150, 70, 90 on 10 tracks (`--options`): identical.

### In the game

The same run with the emulated and the native sound; every key-on of the driver (the SND trace) looked
for in the native players' notes, at the same pitch and panning; then the part of the mix the driver
plays, from recordings (`compare_native_sound.py`, `=mute` taken away from both).

| run | key-ons found | loudness | envelope | worst 5 s |
|---|---|---|---|---|
| IE2, new game, 318 s (`M206`, `M205`) | 3 018 of 3 022 | +0.02 dB | 0.9998 | 0.07 dB |
| IE1, new game, 159 s | 1 004 of 1 004 | +0.02 dB | 1.0000 | 0.09 dB |
| IE2, a match and its technique, 157 s | 1 266 of 1 266 | 0.00 dB | 1.0000 | |
| IE2, a town, menus | 652 of 652, 469 of 469 | | | |
| IE2, a full match, 750 s | 12 204 of 12 212 | | | |
| IE2, 2 s of rewind in a match | 522 of 522 | | | |

The timing is within 6 samples (0.2 ms) in the match. The 4 notes of the new game found no free voice in the native
player when all 16 were taken. The 8 of the match are one sound effect (`2D_000`) at another random
key: the native player had its own random numbers. It now takes the driver's (globals + 0x34):
the same match again up to 450 s, 6 789 of 6 789. The other way round, 6 quiet notes of the match's music are native only, when the
voices are taken.
A volume fade of the game reaches the native player one driver tick late, 1 or 2 steps of 127.

A music mod's track still wins over the native music, and the rest of the run is the same.

The native players take 0.13 ms of a 16.7 ms frame on average, 0.21 ms on IE2's heaviest track (`D01`).
The same run of 9 000 frames, three times each way: 29.6 s of processor time emulated, 31.5 s native, on a busy machine where
the same run varies by 4 s.

### What is heard of the interpolation

Against a reference that is limited to the band each sample really has (a long windowed sinc): energy at
frequencies the sample does not have, relative to the sound.

| | channels (held) | native |
|---|---|---|
| `3D_770` (match) | -29.5 dB | -39.4 dB |
| `3D_000` (crowd, ball) | -38.9 dB | -51.6 dB |
| `3D_0710` | -30.8 dB | -36.3 dB |
| `2D_000`, `2D_001` | -45.4, -40.3 dB | -51.4, -47.8 dB |
| `SY_000`, `SY_001` (menus) | -25.9, -25.7 dB | -27.0, -26.3 dB |
| `P18` (match music), `M205`, `M207` | -50.2, -52.3, -48.4 dB | -56.2, -53.4, -66.5 dB |

Clipping is the mix's, the same both ways: 1 219 and 1 243 samples in 25 s of a technique.

## Not done

- The output is still the DS mixer's rate (32 728 Hz): the host plays one stream, and its pacer, rewind
  sound history, fades and `NTR_WAV` recordings all count in DS samples. 48 kHz would add the band
  from 16 to 24 kHz.
- PSG and noise channels: the games' banks have no PSG sample.
- Events the driver has and no file of the two games uses (vibrato by modulation, sustain pedal,
  repeats, volume and panning slides...) are written from its code and not compared.
- The Italian, English, Spanish and Japanese cartridges: not measured. The driver is found the same
  way; if it is not, the sound stays on the channels.

## IE2's voices (NTR_NATIVE_VOICES, 2026-12-31)

`NTR_NATIVE_VOICES=1` (a trial, off by default, no setting yet; apart from `native_sound`). IE2's 457 voices are recorded
at 16 364 Hz, half the mixer's rate. The channels do not play them at that rate: the game fills its ring at 32 728 Hz,
each sample followed by the average of it and the next. That dulls the voice from 4 kHz on and leaves a mirror of it above
8 kHz. The port works out the samples between again, from the 24 recorded ones around (band-limited filter,
`native_voice` in `arm7_sound.cpp`). The recorded samples come out untouched (within 1 out of 32 768
where the wave is close to a straight line).

A voice is recognised by its samples, not by its file: a stream where every other sample is that average. So a mod's voice
counts too, nothing is added to savestates, and any other stream (the jingles, the videos, all of IE1's) plays as it is.
With the option on every stream is 23 samples late (0.7 ms).

Measured on five streams of the French cartridge, each played by the game in place of the title's (`TITLE.SAD`, by a
local mod), recorded with and without the option:

| Band | Three mono voices | A stereo one |
|---|---|---|
| under 2 kHz | +0.0 to +0.2 dB | the same |
| 4 to 5 kHz | +1.6 dB | +1.6 dB |
| 6 to 7 kHz | +3.3 to +3.5 dB | +3.4 dB |
| 10 to 13 kHz (the mirror) | -24 to -59 dB | -18 to -20 dB |

The jingle `J01` (32 728 Hz): every sample the same, 0.7 ms later. In the stereo voice, about 20 times in 10 s one sample of
the left side is not what the averages around it were made from, always at the start of a block of the ring; there the
game's samples are played for 1.4 ms. It is so without the option too; not looked into.

Not done: heard in a match (the voices were measured in the title screen), and judged by ear.

## Tests

`tools/tests/test_native_sound.py` builds `tools/tests/cpp/native_sound_test.cpp`: synthetic banks
and sequences (no game data): parsing and broken files, event lengths, ADPCM, the driver's ticks,
tempo and tempo rate, pitch and DS timers, envelopes, volumes cut down as the driver's, panning,
loops and the end of a song, the voices (a group's limit, other sequences' voices, a channel
taken), suspension, interpolation, reverb, seeking, LFOs, sound effects, and the player's state.

`tools/tests/test_sound_mixer.py` (`cpp/sound_test.cpp`) gives `arm7_sound.cpp` a small driver in a
fake main RAM: the native player covers its channel, at the same samples as the channel's; follows
the volume; is suspended and goes on; ends when its channel is taken; and an unreadable bank,
sequence, driver or a stream leave exactly the channel's sound. The voices: the tone and its mirror, the recorded
samples untouched, any other stream only later.

`tools/tests/test_ie2_native_music_state.py` and `test_ie2_native_sfx_state.py` (need the game): a
state saved while music or an effect plays and loaded in a new process gives the same sound, sample
for sample, as the run that saved it.

Tools (your own cartridge; nothing of the game goes in the repository): `dse_reference.py` above;
`compare_native_sound.py`, recordings of the same run with and without the native sound;
`cpp/native_sound_render.cpp`, a track of your pack to a WAV file at 48 kHz.
