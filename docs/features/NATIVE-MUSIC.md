# Native music (roadmap 4.9, step 4 of the native port)

`[audio] native_sound = true` (pause menu › Sound › "Native music (test)"; off by default) plays
IE1 and IE2's **music tracks** with the port's own sequencer and mixer instead of the DS sound
channels. Sound effects, voices, jingles and the videos' sound stay on the emulated channels.
`[audio] native_reverb` adds a light room reverb to that music.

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
- Sound effects (`sedl` sequences) stay on the channels.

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

Listening: `tools/tests/cpp/native_sound_render.cpp` renders a track of your own pack to a WAV
file (48 kHz, sinc, optional reverb, `nolfo` to hear the LFOs' part, `SR_000_D:SR_000` for a
sequence with a bank of another name) and writes its notes for the comparison.
