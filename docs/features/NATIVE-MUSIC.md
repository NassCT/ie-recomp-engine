# Native music and sound effects (roadmap 4.9, step 4 of the native port)

`[audio] native_sound = true` (pause menu › Sound › "Native sound (test)"; off by default) plays
IE1 and IE2's **music tracks** and **sound effects** with the port's own sequencer and mixer
instead of the DS sound channels. Voices, the streamed jingles and the videos' sound (`.SAD`
files) stay on the emulated channels. `[audio] native_reverb` adds a light room reverb to the
music. The sound effects are described in [their own section](#sound-effects).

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

`runtime/src/native_sound.cpp` reads both formats and plays a sequence with its bank, in floating
point at any rate (the engine mixes it at the DS mixer's 32 728 Hz; the listening tool renders
48 kHz), with 8-tap windowed-sinc interpolation of the samples, the driver's envelope stages and
tables, squared volume levels, the driver's panning sums and an optional reverb.

`runtime/src/arm7_sound.cpp` uses the path of the music mods: a channel set up with a sample of a
music bank (a `swdl` whose `smdl` of the same name is in main RAM) is muted, and the track's
sequence and bank, copied from main RAM where the game loaded them, are played by the native
player from the bank's first note. A mod's `music/<track>.wav` wins over it. Then, so that it stays
the game's music:

- **Tempo**: the driver counts its 100.01 Hz timer as 100 Hz; the player runs that much faster
  (`driver_tempo_scale`). Without it, the music falls 1 ms behind every 10 s.
- **The game's sequencer**: when the track starts, the words of main RAM that point into each
  track's events are noted; those that move are the driver's track pointers. Once a frame each
  native track is compared with the game's; if they differ for 3 checks in a row (50 ms), the
  native track is moved there, silently (`Player::seek_track`), and waits if the game's did not
  move (the game paused its music: a dialogue, a menu).
- **The game's fades**: over 20 ms blocks, the volume of the bank's DS channels is compared with
  the native voices' (they match within a few percent while the game plays normally); a clear drop
  (the game fading or stopping its music) is followed smoothly.

- **The programs' LFOs** (tremolo, vibrato, auto-pan; see below) run on the driver's 100 Hz tick,
  as the driver's do.
- **Savestates and rewind**: the player's whole state (tracks, voices, envelopes, LFOs, the next
  rendered samples, the following above) is saved in the state (section `NMUS`, after `SND `),
  and the sequence and bank are read again from the restored main RAM at the same addresses. After
  a load the music goes on where it was, sample for sample
  (`tools/tests/test_ie2_native_music_state.py`); it no longer starts the song again.

### Which bank a sequence plays with

The driver does not go by names. It keeps a list of the wave banks loaded, each with the id at
+0x0E of its file (IE2 `BEEF`: `0x02041d94` looks a bank up by id; the list starts at
`0x020fa1e8` + 0x664, next bank at +0x24), and a sequence plays with the bank of its own id (+0x0E
of the `smdl`). Almost every sequence has a bank of the same name and the same id (M206.SMD and
M206.SWD: 0x0701). The exceptions in the packs: IE2's `SR_000_D` (id 0x0002, bank `SR_000`) and
IE1's `E01_EDIT` (id 0x0001, bank `E01`); every other sequence of both games has a bank of its
own name. Ids are not unique (IE2: M206 and P01 are both 0x0701; every `SR_` file has 0x0002),
so the engine takes the sequence of the bank's name, else the sequence in main RAM with the
bank's id whose name starts with the bank's (`SR_000_D` for `SR_000`), else the only one with
that id.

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

Each tick adds `(value >> 8) * fade_level >> 16` to the voice's pitch, volume or pan word; the
volume and the pan take it `>> 6`, added to the voice's volume byte (velocity × program volume
× split volume / 127²) and to its pan before their clamps. Example, M205's auto-pan (amplitude
1000, period 800 ms): the emulated trace (`[snd] cmd 21`) moves the channel's pan from 64 to 95
in 39 ticks and back, the native player the same.

## Measured against the emulated driver

Method: `tools/tests/compare_native_sound.py` (needs your own game; nothing of the game goes in the
repository). One scripted run of IE2 (`BEEF`, new game route of `test_ie2_newgame.py`, 19 000
frames, `NTR_RTC` fixed and a fresh `NTR_SAVE` for each run) recorded three times with `NTR_WAV`:
emulated (`NTR_NATIVE_SOUND=0`, with `NTR_DUMP_SND=1`), native (`=1`) and native muted (`=mute`).
The three runs are identical before the music starts; the music alone is each run minus the muted
one. The same on IE1 (`YEEF`, new game route of `test_ie1_regions.py`, 9 520 frames).

| | IE2 M206 (cutscene, 109 s) | IE2 M205 (first walk, 86 s) | IE1 M01 (35 s) |
|---|---|---|---|
| notes matched (emulated trace / native render, first 60 s) | 539 / 539 | 1453 / 1453 | 582 / 589 |
| note timing, mean / max | 2.6 ms / 5.5 ms | 0.05 ms / 0.26 ms | 5.8 ms / 10.8 ms |
| pitch, mean / max | 1.5 / 9 cents (DS timer rounding) | 1.5 / 9 cents | 1.9 / 8.8 cents |
| panning equal | 99.3 % | 100 % | 100 % |
| key-on volume, emulated / native | 0.994 | 1.027 | 1.023 |
| loudness (in-game) | -0.18 dB | -0.27 dB | -0.43 dB |
| loudness envelope correlation (50 ms) | 0.906 | 0.944 | 0.981 |
| spectrum correlation (50 Hz-14 kHz) | 0.991 | 0.996 | 0.981 |
| per band | within 0.5 dB | within 0.3 dB | within 0.5 dB |

With the LFOs and the banks of another name (same runs, recorded again; the note rows above do not
change: the LFOs do not move key-ons). The stereo balance is (R - L) / (R + L) over 50 ms windows,
correlated between the emulated and native music:

| | IE2 M206 | IE2 M205 | IE1 M01 | IE1 E01 (sequence E01_EDIT, 42 s, new) |
|---|---|---|---|---|
| loudness (in-game) | -0.30 dB | -0.24 dB | -0.43 dB | -0.31 dB |
| loudness envelope correlation (50 ms) | 0.912 (was 0.906) | 0.946 (was 0.944) | 0.981 | 0.995 |
| spectrum correlation (50 Hz-14 kHz) | 0.991 | 0.996 | 0.981 | 0.994 |
| stereo balance correlation (50 ms) | 0.763 (was 0.753) | **0.877 (was 0.359)**: its auto-pan | - | - |
| per band | within 0.5 dB | within 0.3 dB | within 0.5 dB | within 0.3 dB |

Envelopes, per sample, over each note's life (`[snd] cmd 20` against the native voice's level every
10 ms): within 1 to 3 volume steps, note lengths within 5 %.

The pitch rule was found this way: the key plus the split's transpose against the sample's root
key; the split's own root key and its fine and coarse tunings do not change the pitch (a first
version that used them was 5 to 7 semitones off on 5 of 39 samples). Levels are squares over 128
(a first version over 127 was 7 % low).

## Not done yet

- IE1: compared on one track only (M01).
- The output is still the DS mixer's rate (32 728 Hz), the native music too: the host plays one
  stream, and its pacer, rewind sound history, fades and `NTR_WAV` recordings all count in DS
  samples. A 48 kHz output (the native player already renders at any rate) means resampling the
  channels' mix to 48 kHz and moving all of these to the new rate; left for later, the gain being
  the band from 16 to 24 kHz.
- The LFO modes 2-3 (scaled by the track's modulation, events `0xE4`-`0xF1`) and the random
  shapes (the driver's random generator is not reproduced): none of the games' music uses them.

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

**What the engine does** (no hook, no address: the players are found by their tag): a channel
set up with the start of a sample of a sound effect bank (a bank with a `sedl` of the same name: just
before it in IE2, elsewhere in main RAM in IE1) is muted.
When the driver starts it, the players are read: a player with a new start whose first note is
that very sample (bank address + the sample's offset in the file) gets a native player, from its
first note, with the driver's own counter. A sound the driver gives no channel to (all taken by
sounds of a higher priority) gets none, as on the DS. Once a frame, each native sound takes the
volume, pan and pitch of its group, follows the game's tracks (as the music) and is released when
the game's player stops (the game stopped it, or played another sound on that player). The
native sounds are in savestates and rewind states (section `NSFX`, after `NMUS`).

Four rules of the driver were found by the measures below, and the player now follows them:

- **Its ticks**: the sequence advances on the driver's 100 Hz ticks, not evenly: each tick adds
  ticks per quarter note x 10 000 to a counter, and while the counter is *over* (not equal to) a
  quarter note in microseconds, one is taken off for one tick of the sequence (48 ticks at 120 bpm:
  24 ticks of the sequence every 25 of the driver). Spread evenly, the notes after the first came
  up to 10 ms late (`dse::PlayerOptions::driver_ticks`, only the sound effects for now).
- **The DS timer**: a channel plays at the bus clock / 2 over a whole timer, cut down. A sound
  effect played 10 to 20 times faster than its sample (some do) is up to a third of a semitone
  higher than the exact pitch (`ds_timer_pitch`, sound effects only).
- **The tuning of a key split** counts against the sample's: coarse + fine / 256 semitones, the fine
  byte unsigned. The sound effects layer two splits on each key, one detuned (`-1` and `133/256`:
  half a semitone lower) for a chorus. In the music the two tunings are equal in 2 496 of 2 532
  splits of IE2 (1 141 of 1 192 in IE1), which is why the first rule ("tunings ignored") matched
  it; the 36 others are now a few cents closer (not measured again).
- **Event `0x95`** waits until the track's notes are released *or have ended*: a one-shot note
  ends with its sample, and the sound goes on then (it waited 0xFFFFFF ticks before).

### Measured

The regress case `match-technique` (`tools/regress_cases.json`: the match against Epsilon, from
its save, with the match bot; 9 400 frames, 157 s), recorded with `NTR_NATIVE_SOUND=0`, `=sfx`
and `=sfxmute` (the music emulated in all three; the sound effects alone = a run minus the muted
one), `tools/tests/compare_native_sound.py sfx` and `music`:

| | |
|---|---|
| sounds started (given a native player) | 199, 11 banks (`SY_000`, `SY_001`, `2D_000`, `2D_001`, `2D_010`, `3D_000`, `3D_003_32`, `3D_0710`, `3D_770`, `3D_900`, `3D_901`) |
| key-ons of the driver / native notes / matched | 297 / 297 / 297 (100 %, none extra) |
| timing, mean / max | 0.01 ms / 0.12 ms |
| pitch | exact (0.00 cents) |
| panning within one step | 100 % |
| key-on volume, emulated / native | 1.063 |
| loudness (154.7 s) | -0.63 dB |
| loudness envelope correlation (50 ms) | 0.997 |
| spectrum correlation (50 Hz-14 kHz) | 0.990; per band -0.3 to -0.7 dB |
| left/right correlation, emulated / native | 0.214 / 0.223 |

IE1 (`YEEF`, the new game route of `test_ie1_regions.py`, 9 520 frames, 157 s): 60 sounds started
(`SY_001`, `3D_900`, `3D_901`), 112 key-ons of sound effects, 112 native notes, all matched, none
extra; timing 0.01 ms mean (0.09 ms max), pitch exact, panning 100 %, loudness -0.50 dB, loudness
envelope correlation 0.995, spectrum correlation 0.996 (bands -0.2 to -0.7 dB). IE1 loads a sound
effect file apart from its bank (`SY_001.SWD` before `SY_001.SED`): the engine pairs them by name.
The tool also counts 6 key-ons of the title screen's streams, whose ring buffer the game puts over
an old bank's place in memory: they are no sound effect (the engine leaves them on the channels).

The first version matched 40 of 297 key-ons in 10 ms (then 297, 63 notes extra, timing 2.4 ms,
pitch 9 cents) before the four rules above.

Not done yet for the sound effects: the level is 0.6 dB low, as each volume byte counts as its
square over 128 while the driver goes through the SDK's decibel table (`SND_CalcChannelVolume`);
voice stealing by the music after a sound has started (the driver may take a sound's channel for
a note of higher priority; the native sound plays on); the options' tempo rate.

## Tests

`tools/tests/test_native_sound.py` builds `tools/tests/cpp/native_sound_test.cpp`: synthetic banks
and sequences (no game data): parsing and broken files, event lengths, ADPCM, note timing and
tempo, the driver's tempo scale, pitch (transpose, tunings ignored, pitch bend, any output rate),
envelope stages, volume, expression and panning, loops and the end of a song, octave changes kept,
durations kept, interpolation (sinc closer to a sine than linear and nearest), reverb tail, seeking
and holding a track, the voices' summed level, the LFOs (tremolo depth and cycle, delay and
fade-in, auto-pan both ways, vibrato of a semitone), and the player's state (saved halfway and
loaded in another player: the same samples to the last one; a state that does not fit refused).

`tools/tests/test_ie2_native_music_state.py` (needs the game): a state saved during M206 and
loaded in a new process gives the same sound, sample for sample, as the run that saved it.
`tools/tests/test_ie2_native_sfx_state.py` (needs the game): the same for a sound effect, the
title screen's six-note jingle, saved in the middle.

The sequencer test also covers the sound effects: an entry read from its header and chunks
(broken ones refused), a one-shot note followed by `0x95` (the sound ends with its sample), the
call's volume (squared) and pan, the game stopping it, the driver's ticks, the split's tuning
against the sample's, and the mix in the player's state.

Listening: `tools/tests/cpp/native_sound_render.cpp` renders a track of your own pack to a WAV
file (48 kHz, sinc, optional reverb, `nolfo` to hear the LFOs' part, `SR_000_D:SR_000` for a
sequence with a bank of another name) and writes its notes for the comparison.
