# Speedrun timer and match statistics

Two features of the port, for Inazuma Eleven 2 and Inazuma Eleven 1 (roadmap 4.9, ideas 2 and 3 of
[`IDEES.md`](../IDEES.md)). Code: `runtime/include/ntr/speedrun.h` and `runtime/src/speedrun.cpp` (the timer),
`runtime/include/ntr/match_stats.h` (the statistics), `runtime/src/speedrun_game.cpp` (what the game's memory
says, each frame), `runtime/ui/ui.cpp` (the corner timer, the card and the pause menu pages).

## Speedrun timer

Solo only, **off by default**: pause menu › Game › SPEEDRUN › *Speedrun timer* (`[ui] speedrun_timer`), with
the corner it sits in (`[ui] speedrun_corner`: `top_left` by default, `top_right`, `bottom_left`, `bottom_right`).
Online it is neither shown nor counted.

| What | How |
|---|---|
| Time | **In-game time**: the game's own frames (59.8261 a second), loadings included as on the console. The pause menu stops the game, so its time is not counted. |
| Start | When the player leaves the title screen for the story (a new game or *Continue*), or **L + R + Select held one second** (any keyboard or gamepad binding of those DS buttons), or *New run* in the pause menu's Speedrun page. |
| Splits | By themselves: each **story match won** (11 against 11, the score read when the match's overlay goes away; the 4-a-side duels of the field are not milestones), each **new chapter** (read from the save, so at the first save of the chapter), and **the end** of the story (the save says the story is finished: the run ends there). Each milestone splits once per run. |
| Assisted | Rewind, fast forward, loading a savestate (the phone's « back where you left off » excepted) and memory cheats (`NTR_POKE`) mark the run **assisted** for good: the timer shows « ASSISTED » in orange, the run never becomes the personal best and its segments never become best segments. A savestate loaded from the title screen makes the run that starts from it assisted too. |
| Comparison | Against the personal best, with LiveSplit's colours: gold (best segment ever), dark green (ahead and gaining), light green (ahead, losing time), light red (behind, gaining), red (behind and losing). The running time is green ahead of the personal best's next split, red behind. |
| Personal best | The run that went the furthest (most splits), and among those the fastest, when it ends (a new run, the end of the story, the timer switched off, or quitting the game). |

### Splits file

One per game version in the player's data folder: `speedrun/<stem>.json` (`speedrun/ie2firestorm.json`,
`speedrun/ie1.json`...), written after every split and when a run ends. `NTR_SPEEDRUN_FILE` names another file
(tests). Next to it, `speedrun/<stem>.lss` is the same personal best as a **LiveSplit** splits file (game time,
best segments): *Open Splits* in LiveSplit reads it.

```json
{
  "format": "ie-recomp-splits",
  "version": 1,
  "game": "Inazuma Eleven 2 - Tempête de Feu",
  "category": "Any%",
  "timing": "game time (DS frames, 59.8261 a second)",
  "attempts": 3,
  "segments": [
    {"name": "Win: Raimon", "key": "win:raimon", "time": "12:34.567", "frames": 45136,
     "best_segment": "12:30.001", "best_segment_frames": 44863}
  ],
  "best_segments": [{"name": "Win: Raimon", "key": "win:raimon", "time": "12:30.001", "frames": 44863}],
  "last_run": {"time": "13:00.000", "frames": 46667, "assisted": false, "assisted_by": [], "splits": []}
}
```

`segments` is the personal best (LiveSplit's « export splits »: a name and a time per segment); `key` is the
milestone's id, the same in every language (`chapter:3`, `win:<rival's team in ASCII>`, `win:#2` for the second win of the run against a rival the story has not named yet, `end`), so a run in French
compares with a run in English.

## Match statistics

Off by default (`[ui] match_stats`, pause menu › Game › *Match statistics*): a card at the top of the screen for
12 seconds after the final whistle, and the **Match** page of the pause menu, live during a match and with the last
match afterwards. Read from the game's memory every frame of the match, never written. Solo and online alike.

| Statistic | What is counted |
|---|---|
| Goals | The real score (`NTR_MATCH_GOALS_REAL`), the one the result is decided from. It changes as the shot leaves: during the match the pause menu's page holds its numbers until the game shows the goal (`match_goals_now`). |
| Possession | The frames of open play (the play screen in state 4) where a player of each team holds the ball (the ball's holder), as a share; unknown before a player holds the ball in open play; percentages always add up to 100. |
| Shots | A kick (the holder lets the ball go) that comes within 64 pixels of the rival's known keeper position before anybody holds it again, or that ends in a goal. |
| Saves | A shot of the rival that the keeper ends up holding. |
| Passes | A kick received by a teammate of the kicker. |
| Balls won | The ball taken from the rival: a tackle or a duel won (the holder changes team), a kick intercepted, a loose ball picked up. |
| Techniques | A player on the field spending TP (TP never goes down otherwise). |
| TP spent | Sum of observed TP decreases for the same player in the same slot. Recovery or a substitution does not count: an indication of technique resource consumption, not an estimate of unseen events. |
| Fouls | Not counted: IE2's matches have none to read (free kicks come from the story's scripts and rules). |

### Optional solo practice targets (hidden trial)

The existing Match page has three optional targets: score two goals, use three techniques, and score one
goal within a cumulative 40 TP budget. Progress begins at the first observed match frame (no credit
for earlier goals if the player joined late). The budget is the current observed expenditure, not the
cost of only the shot, and exceeding it removes that target's reached status. The panel is not available
online or with a wireless opponent. Rewind, quick-state loading and debug memory edits interrupt targets
until the next observed match. They are local observations, not achievements, promises of rewards, or
changes to the save; there are no external records. Unmapped cartridges or unmeasured player data do
not display fictitious progress.

### Where it is in memory (every European cartridge)

Measured on 2026-12-22 in the fake emperors' match (save `story3-sav121`, 11 against 11) with the match bot and
`NTR_WATCH`, the same memory as the match difficulty's (`docs/modding/MATCH-AI.md` of the `match-ai` branch).
The addresses are those of the match difficulty (`NTR_MATCH_*` in `runtime/src/game_<game>.h`; `match_on_field()` in
`match_ai.cpp` reads them for both). The French IE2 ones:

| What | Where |
|---|---|
| Match roster | `0x020E0300`, 32 entries of `0xFC` bytes: FP now at `+0x94` and TP now at `+0x96` (halfwords; FP comes back slowly as the player rests, TP drops by a technique's cost: 93 → 37 for the rival who scored), the pointer to the player's place (x, y in 1/4096 of a pixel) at `+0xE8`, the flags at `+0xF0` (`0x80`: a keeper, whatever his slot), the slot at `+0xF4` (0-15 the player's team, 16-31 the rivals, 32 and more the bench). Unused entries have no place pointer. |
| Ball | `0x020C4940`: x, y, z (1/4096 of a pixel); `+0x48` the holder's **slot** (his roster index only when our bench has five players), -1 when nobody holds it |
| Play screen | the scene manager `0x0219B920` + 0x80, class `0x0212A908`: `+8` is 4 and `+0x20` is 1 in open play |

The Japanese IE1 shows the goals only, with a line saying so: its TP are not found yet (`NTR_MATCH_ROSTER_TP`). Seen in
matches of the French IE1 and IE2; the English, Italian and Spanish cartridges use their moved addresses, not played.

## Tests and tools

- `tools/tests/test_speedrun_stats.py`: the timer's and the statistics' logic in C++ (`tools/tests/cpp/speedrun_test.cpp`:
  time format, splits, personal best, best segments, colours, assisted runs, the JSON file and the `.lss`;
  possession, passes, shots, saves, balls won, goals, techniques on synthetic frames), the settings and the six
  catalogues.
- `NTR_STATS_LOG=n` writes a `[stats]` line every n frames of a match (holder, ball, running totals); the end of
  every match writes one `[stats] match over ...` line, and the timer writes `[speedrun]` lines (start, splits,
  assisted, personal best). With the match bot (`tools/bot/drive.py`, [`BOT.md`](../development/BOT.md)) and
  `NTR_CONFIG` naming a settings file with `speedrun_timer = true`, a headless run checks both.
