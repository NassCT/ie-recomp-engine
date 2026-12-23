# The rivals' play in a match (IE2, IE1) and the match difficulty

What drives the players of a match in Inazuma Eleven 2 (French cartridges, `ie2fr`: Tempête de Feu and Tempête de
Glace), as far as it was measured, and how the port's **match difficulty** (`[game] match_difficulty`, pause menu
› General) builds on it. Roadmap 4.1.d. IE1 shares the same match engine: its addresses and measurements are in
the "IE1" section at the end (roadmap 4.6).

Everything here was measured on 2026-12-22 in the match against the fake emperors (save `story3-sav121`, 11
against 11) with `NTR_WATCH` (who reads and writes a RAM range), `NTR_POKE` and the match bot
(`tools/bot/`, [`BOT.md`](../development/BOT.md)). Addresses are the French cartridges'; the European ones
(`ie2en`, `ie2it`, `ie2es`) have their bss and overlays lower (see "Other cartridges").

## Where the match lives

| What | Where | Notes |
|---|---|---|
| Match code | overlay 1 (`0x020FCE40`–`0x0212BD40`) and overlay 94 (`0x02178740`–`0x021868E0`), plus main | Overlay 94 holds the per-player updates: the order of each player (`0x0217BF08`, called by `0x02180DA4`) and the radar (`0x02180A94`) |
| Match roster | `0x020E0300`, `0xFC` bytes an entry, up to 32 | One entry per player of both teams, bench included; the ball's holder is an index of it |
| Places | ov001 bss `0x0212BEA8`, `0x20` bytes a player | x, y, z (1/4096 of a pixel); +0x0C an angle (probably where he faces) |
| Orders | ov001 bss `0x0212CF28`, `0x90` bytes a player | +0x00 x, +0x04 y: **where the player runs to**; +0x1C the state of the order |
| Ball | `0x020C4940` | x, y, z; +0x0C–0x14 the previous place; +0x48 the holder (roster index, -1: none) |
| Radar | `*0x020E9378` (`0x02269F00`), `0x40` bytes a slot | A copy of x, y every few frames for the bottom screen's map (slots 0-15 ours, 16-31 the rivals') |
| Play screen | scene manager `0x0219B920` + 0x80, class `0x0212A908` | Its word +8 is 4 and its byte +0x20 is 1 in open play (`tools/bot/ie2_match.py` PLAY) |
| Score | `0x020CA408` (ours, theirs) | `NTR_MATCH_GOALS_REAL` in `runtime/src/game_ie2fr.h` |

### A roster entry

| Offset | Size | Meaning |
|---|---|---|
| 0x00 | 32 | The player's name (game letters); `???` for a rival the story has not named yet |
| 0x94 | 2 × 2 | FP now, FP max (FP goes down as he runs, up when he rests) |
| 0x98 | 2 × 2 | TP now, TP max |
| 0xD0 | 0x16 | The match stats: two halfwords and their resets (+0x04, +0x06), then at **+0x08 the 7 stats the match uses** and at **+0x0F the 7 base stats**, in the order kick, body, control, guard, speed, stamina, guts (as `units.dat`, [`IE2-DATA.md`](IE2-DATA.md)) |
| 0xE8 | 4 | Pointer to the player's place |
| 0xEC | 4 | Pointer to the player's order |
| 0xF4 | 2 | Slot: 0-15 the player's team (0 the keeper), 16-31 the rivals (16 the keeper), 32 and more the bench |

The match stats are recomputed often (46 times in 8 000 frames of play for one rival): `MatchStats_Reset` (`0x02083760`) puts the two halfwords back and copies the 7 base stats over the 7 the match
uses, then `0x0208378C` adds the bonuses (a signed byte per stat, clamped to 0..255; halfwords clamped to 999).
`0x0207EA60` writes the base stats themselves (42 times in the same frames); where it takes them from is not
measured yet.

### Orders

Every player's movement follows his order: the game walks (or runs) him to the order's x, y at his own speed.
Checked with `NTR_POKE`: the order of a rival set to (100, 100) every frame brought him there in less than 1 200
frames of play, walking (two reads 400 frames apart on the way), then he stayed. The AI rewrites an order every 10 to 20 frames (`0x0217C404` in overlay 94,
287 times in 4 000 frames for one rival; also `0x0206FE9C` in main).

The state (+0x1C, low byte) says what the order is: `0x0E`, `0x2D`, `0x2F` and `0x02` are ordinary runs (back to
the formation, towards the ball, kick-off places), `0x18`/`0x19` the ball holder's dribble, `0x11`, `0x10`, `0x0A`,
`0x2B`... other actions (a tackle, a duel, a kick); the high bytes count down during some of them.

## Who decides what

Found on 2026-12-22 with the `--trace` build (`NTR_PROFILE`, `NTR_TRACE_LOG`), `NTR_WATCH` on the orders and the
disassembly of the routines named below (French cartridges; the same function names are `func_<address>` in
`config/ie2fr/dsd`). The match AI lives in **main** (`0x02062000`–`0x02088000`), **overlay 94** (per-player
updates) and **overlay 15** (the match screen: ball physics, kicks, the two random number generators).

### Actions: SetAction

Every decision ends in **SetAction** (`0x02066260`, `(match, player, action, -1, target pointer, …)`): it
writes the player's order (+0x1C the action, +0x08/+0x0C a kick target, `0x80000000` for none, +0x00/+0x04 where
to run) from a table of 0x18-byte entries (`[match + 0xC18] + action × 0x18`). The "states" of an order are these
actions:

| Action | Set by | Meaning (measured) |
|---|---|---|
| `0x02` | ov094 `0x02181514`, `0x02182424`, main `0x02063E90` | back to the formation (kick-off, after a kick) |
| `0x0A` | ov094 `0x02182164` | the player **we** control runs (never a rival) |
| `0x0E`, `0x2F` | ov094 `0x02181BB8` (`0x02181E5C`) | runs of the players without the ball (positioning) |
| `0x10`, `0x11` | main `0x02064470`, ov094 `0x0217F5D0` | going to receive a pass, the receiver's run |
| `0x18`, `0x19` | ov094 `0x021815F4` | **dribble** (the AI holder; `0x18` with a target from `0x0217AEF0`) |
| `0x1A` | main `0x02067504` | **pass** (kick target = a spot ahead of the receiver) |
| `0x1B` | main `0x02067504` | **shot** (kick target behind our goal line) |
| `0x1C` | main `0x02067504` | another kick of the holder (clearance or lob; not seen in the measures) |
| `0x2B`, `0x2D` | main `0x02066798`, ov094 `0x02181BB8` | runs towards the ball / pressing |
| `0x30`, `0x32` | ov094 `0x02182164`, `0x02182424` | ball receptions |

A kick is then started by `0x02064968` (main) when the order's action is a kick (its table byte +0xD is 4 or 5):
`0x02141D2C` (ov015) sends the ball to the order's kick target; our own kicks (the stylus) reach the same
routine from ov001 (`0x02107868`).

### The rival with the ball

`0x021815C0` (ov094) runs for a holder; for a player the game controls (roster +0xF0 bit 0x40) it calls
**`0x021815F4`**:

1. **`0x02067504` (main): shoot or pass?** It rolls `rand(100)` (generator B, `0x02131D58`) and asks:
   - **ShotZone** `0x02182CE8` (ov094): `rand(30)` (+15 when the team's flag +0x118BC bit 1 is set) is greater
     than the order's +0x24 (a halfword SetAction carries over): may he think of a shot at all?
   - the shot's target `0x01FFE87C` (ITCM), then **ShotChance** `0x020700A4` (main): `rand(100) <` the
     player's **shot tendency** (roster +0xC1, signed) + a per-situation value (table `0x020C6948`, 0x88-byte
     rows, by the zone `0x0207A334` gives) + the team's (+0x36 of `0x0206B704`), at most 100 → **shot** (`0x1B`).
   - otherwise, when the team passes (flag bit 0) and he is marked (a rival within 32 px, `0x0218149C`) or the
     roll is over 50: **PassTarget** `0x02068294` (main) and **PassChance** `0x02070180` (the same as ShotChance
     with the pass tendency +0xC2) → **pass** (`0x1A`) to the target PassTarget wrote; a `rand(5)` + 3 delay.
2. If nothing was kicked: **dribble** (`0x18`) towards a spot `0x0217AEF0` picks.

**PassTarget** `0x02068294` walks the holder's team in its order (**TeamMember** `0x0207B470`: the i-th of
11, team = roster +0xB6) and takes the **first** teammate that passes its checks: not the keeper, ahead
(`0x01FFE92C`), a spot 24 px in front of him on the field (`0x02086B2C`), 32 to 120 px away, no rival within
32 px of the spot (`0x02181704`) and a clear lane (`0x01FFE4A4`, which also computes the kick). A second loop
takes a teammate within 32 px. It does not look for the most open receiver.

### Duels, techniques, tackles

- Duel results: `0x0217DA60` (ov094) compares the two players' powers (`0x0206A130` for an action type 4 to
  10: 4, 5 and 6 the holder's three commands, 7 and 8 the defender's, 9 and 10 the special cases), with a
  random chance by the difference of a stat (+0xAA) for the cases decided outright (`rand(100)` against 90, 50,
  40… %).
- Field duels (the duel screen, match state `0x0B`): `0x02076570` (main) calls `0x02076280`, which takes the
  power of both commands with `0x0206A130` (match, player, command, type): in the two duels of the trace, type 1
  for our holder's command and type 3 for the rival's (`0x0206A130` is also used by `0x0206C874`, `0x0206CA60`,
  ov015 `0x02145758` and ov094 `0x02179B70`). Where the rival's command is chosen comes before `0x02076570` and
  was not isolated.
- The rivals' **technique** choice (TP) was not isolated: in 6 000 frames of the fake emperors' match (expert)
  no rival's TP (roster +0x98) went down (`NTR_WATCH`: one write each, `0x02082288`), so no rival took a
  technique there. To find next: the duel screen's choice for the AI side (match state
  `0x0B`) and the shot technique of a rival striker.
- Tackles: a rival takes the ball by meeting the holder (a duel, or `0x0217D12C`/`0x0217D59C` when the ball
  is loose); there is no separate "tackle" decision for the rivals in the routines above.
- Keepers: not looked at (the difficulty never touches them).

### The random numbers

Two NitroSDK-style 64-bit generators (`MATH_Rand32`: × `0x5D588B65_6C078965`, + `0x269EC3`), seeded at the
match start from the vcount and a counter (`0x02131C80`, ov015): A at `0x020C47D8` (`rand(n)` `0x02131D04`),
B at `0x020C47F0` (`0x02131D58`). The difficulty's hooks call the game's routines first, so the draws stay the
game's.

## The match difficulty

`runtime/src/match_ai.cpp` and `runtime/src/match_ai_hooks.cpp`, addresses in `runtime/src/game_ie2<cartridge>.h`
(`NTR_MATCH_*`). Three levels:

| Level | `match_difficulty` | What changes |
|---|---|---|
| Normal | `normal` (default) | Nothing: the original game |
| Hard | `hard` | Pressing (1 rival on our holder), marking (3 of our forwards), 1 rival on a loose ball, 1 run ahead when they have the ball; base stats +10 % |
| Expert | `expert` | Pressing by 2, marking of 4 (closer, 18 px goal-side instead of 26), 2 on a loose ball, 2 runs ahead; base stats +20 % |

- **Orders:** every frame of open play (the play screen in state 4), some rivals get a new place in their order. The
  game moves them there itself, at their speed: nobody teleports, no rule changes. Only rivals whose order is an ordinary run are touched (never a duel, a kick,
  a set piece), never a keeper, never our players.
  - We have the ball: the nearest rivals go onto our holder, a little goal-side; the others mark our forwards
    nearest their goal, standing between each forward and the goal.
  - Nobody has it: the nearest rivals go for it.
  - They have it: their forwards run into the open space ahead of the ball (a 5 × 3 grid ahead, the place farthest
    from our players, forward first). The holder keeps the game's own order: steering him away from our players
    (as the match bot dribbles) was measured and made the rivals weaker (see below), so it was left out.
- **Decisions** (`match_ai_hooks.cpp`, see "Who decides what"), **off by default** (`NTR_MATCH_DECISIONS=1`
  turns them on): no variant measured below beat the orders and stats alone, so they stay a tool for the next
  measurements. The runtime hooks the game's routines with the native mods' registry (`mod_hooks.h`), before
  any mod is loaded (`mods_apply`). The routine always runs first, so the game's dice are rolled as usual and the
  kick is the game's own; only the answer changes, for a rival field player (slots 17-31: never a keeper, never
  ours):
  - **Shots:** ShotZone and ShotChance answer yes for a rival within 100 px (hard) or 120 px (expert) of the middle
    of our goal line, not from beside the post (`|dx| ≤ 0.9 |dy| + 50`). Elsewhere the game decides.
    `NTR_MATCH_SHOTS="hard range,expert range,veto"` replaces it (veto 1: expert refuses long shots from a closed
    angle).
  - **Passes** (`NTR_MATCH_PASSES`): 2 (default) only the pass PassTarget makes after a shot was considered:
    TeamMember gives the teammates in the order of `match_pass_order` (the most open one ahead first), so the
    game's first valid receiver is the best one. 1 adds points to PassScore for an open receiver ahead
    (`match_pass_bonus`: our nearest player 55 or 90 px away +1 or +2, 40 or 100 px nearer our goal +1 or +2,
    behind −2, expert +1); 3 takes points from marked receivers (−2 under 35 px, −3 under 20); 4 gives points for
    openness alone; 0 nothing.
  - Not changed: duels and techniques (the AI's choice was not isolated), tackles, the keepers.
  - `NTR_MATCH_LOG=1` logs every answer changed.
- **Stats:** a hook after `MatchStats_Reset` (`0x02083760`, the same in every IE2 cartridge) scales a rival's base
  stats by 110 or 120 % (at most 255) after the game's copy; the bonuses are added on top as usual. Our players are
  never changed. In IE1 the game calls `MatchStats_Reset` (`0x02081B44`) only while a match is set up (13 times
  for a rival between Silvia's menu and the kick-off, never in 5 500 frames of play): a level chosen during a match
  moves the players at once, and its stats count from the next match. (It was a generated hle hook of `config/ie2fr/hle.tsv` before; the runtime hook works on every
  cartridge without regenerating the code.)
- **Stateless:** read again from memory every frame; savestates, rewind and scripted runs see the same thing.
- **Online:** always normal (fair play), and the setting is not shown (it is among the port features of the General
  page, which online hides).
- `NTR_MATCH_DIFFICULTY=normal|hard|expert` takes priority over the setting (tests, measurements).
- Builds made with `NTR_NO_MOD_HOOKS` have no hook gates: the orders still work, the stats and the decisions do not.

### Other cartridges

| Cartridge | Bss and overlays | Status |
|---|---|---|
| IE2 French (`ie2fr`, Feu and Glace) | reference | measured (above) |
| IE2 English (`ie2en`) | 0x620 lower | addresses ported; **played** on 2026-12-22: the French save `story3-sav121` loads in the English Firestorm, the match runs, the scene manager pointer `0x020C3ED0` holds `0x0219B300` (0x620 lower: the heap moves too), the play class `0x0212A2E8` is seen in state 4, and the shot hooks fire (`NTR_MATCH_LOG=1`) |
| IE2 Italian (`ie2it`) | 0x3C0 lower | addresses ported, not played (no dump here) |
| IE2 Spanish (`ie2es`) | 0x1E0 lower | addresses ported, not played (no dump here) |
| IE2 German | — | no configuration in the engine (no German IE2 cartridge supported) |
| IE1 French (`ie1`, YEEF) | — | **measured and enabled** (see "IE1" below) |
| IE1 English, Italian, Spanish (`ie1en`, `ie1it`, `ie1es`) | 0x560, 0x200, 0x120 lower than IE1 French | addresses ported, not played |
| IE1 Japanese (`ie1jp`, Preview) | another build | own addresses, see "IE1 Japan" below; not measured |

The addresses were carried with `tools/port_addresses.py --from ie2fr --to <cartridge>` (every code reference
agrees: roster 35/35, ball 165/165, play class, ov094 routines); main's routines (`MatchStats_Reset`,
`ShotChance`, `PassScore`, `PassTarget`, `TeamMember`, `SetAction`, the holder's decision `0x02067504`) are at the
same address in every IE2 cartridge. The scene manager is reached through its pointer in main's bss
(`NTR_MATCH_PLAY_MANAGER_PTR`, French `0x020C44F0`), moved by the same shift.

**IE1** (roadmap 4.6): see the "IE1" section at the end.

## Measurements

The match bot ([`BOT.md`](../development/BOT.md)) plays the fake emperors' match (save `story3-sav121`, a strong
rival for the bot) from the kick-off (savestate after "Oui"), 9 000 frames per run, started 0, 40 and 80 frames
apart, at each level (`NTR_MATCH_DIFFICULTY`). Every 100 frames the bot's log gives the ball's place and its
holder (by distance): 71 or 72 samples a run. Same build for all the runs below (2026-12-22).

| Level | Goals against (3 runs) | Ball near our goal (last 160 px) | Ball in our half | Bot holds the ball | Bot's shots |
|---|---|---|---|---|---|
| Normal | 0, 0, 0 | 10, 9, 9 | 41, 40, 39 | 18, 13, 19 | 0 |
| Hard | 1, 1 (2 runs) | 29, 30 | 36, 39 | 16, 19 | 1, 1 |
| Expert | 2, 2, 2 | 44, 44, 45 | 58, 60, 61 | 13, 12, 12 | 0 |

The bot scored in none of them (this rival is far stronger than the bot's team plays). Normal gives exactly the same
run as before the change (same samples, same score). Before the stats hook was on (orders only), hard already
conceded 1 goal in each of 3 runs (ball near our goal 20, 20, 21) and normal none; an expert that also steered the
rival holder away from our players conceded 1 goal with the ball near our goal only 14 to 16 times, against 27 for
the same expert without it: the steering was left out.

`NTR_MATCH_TUNING=pressers,markers,gap,chasers,runners,percent` replaces the tuning of hard and expert, to measure
variants without rebuilding.

### The rivals' decisions (2026-12-22, roadmap 4.6)

Same protocol, one build for all the runs (`NTR_MATCH_DECISIONS` and the knobs above pick the variant). The
"previous" rows are the orders and stats alone (decisions off, the default): they give exactly the table above,
so the stats hook moved from `hle.tsv` to the runtime's hook registry changes nothing.

| Version | Level | Goals against (3 runs) | Ball near our goal | Ball in our half | Bot holds the ball |
|---|---|---|---|---|---|
| Previous (orders + stats) | Normal | 0, 0, 0 | 10, 9, 9 | 41, 40, 39 | 18, 13, 19 |
| Previous | Hard | 1, 1, 1 | 29, 30, 29 | 36, 39, 37 | 16, 19, 17 |
| Previous | Expert | 2, 2, 2 | 44, 44, 45 | 58, 60, 61 | 13, 12, 12 |
| Decisions 1: shots from 150/190 px, expert veto | Hard | 1, 1, 1 | 29, 30, 29 | 36, 39, 37 | 21, 24, 21 |
| Decisions 1 | Expert | 1, 1, 1 | 46, 46, 46 | 65, 66, 66 | 22, 19, 23 |
| Decisions 2: shots from 150/190 px, PassScore bonus | Hard | 1, 1, 1 | 24, 25, 25 | 39, 42, 40 | 13, 17, 14 |
| Decisions 2 | Expert | 1, 1, 1 | 27, 27, 27 | 48, 49, 51 | 20, 18, 20 |

Then one run each (offset 0), to tell the parts apart:

| Variant (`NTR_MATCH_SHOTS`, `NTR_MATCH_PASSES`) | Level | Goals against | Near our goal | Our half | Bot holds |
|---|---|---|---|---|---|
| shots 100 px, passes 0 | Expert | 2 | 44 | 58 | 15 |
| shots 140 px, passes 0 | Expert | 2 | 44 | 58 | 15 |
| no shots, PassScore bonus (1) | Expert | 1 | 27 | 48 | 20 |
| no shots, PassTarget order (2) | Expert | 2 | 44 | 58 | 13 |
| shots 100 px, order (2) | Expert | 2 | 44 | 58 | 15 |
| no shots, marked receivers lose points (3) | Expert | 2 | 44 | 58 | 13 |
| no shots, openness points (4) | Expert | 2 | 44 | 58 | 13 |
| shots 120 px, marked receivers (3) | Expert | 2 | 44 | 58 | 15 |
| shots 100 px, marked receivers (3) | Hard | 1 | 29 | 36 | 21 |
| shots 100 px, order (2) | Hard | 1 | 29 | 36 | 21 |

What it says, for this match and this bot: the forward PassScore bonus makes the rivals much weaker (ball near our
goal 44 → 27, one goal less): passes to receivers far ahead lose the ball. Shots from 150-190 px cost a goal in
expert (the keeper takes them and the game's own attacks, which score, do not happen); shots from 100-140 px and
the PassTarget order change nothing but give the bot the ball a little more often. The openness bonuses changed
nothing in the run (PassScore already counts the space around the receiver, `0x0217B9B4`). So the decisions stay
off by default; hard and expert are the orders and stats, as measured above. Next leads: the duel commands and
the techniques (TP) of the rivals, and other matches than the fake emperors (a rival that attacks less).

## IE1

IE1 shares IE2's match engine, and the difficulty is enabled on the French cartridge (`ie1`, YEEF) since
2026-12-22 (roadmap 4.6). `runtime/src/game_ie1.h` has the addresses; the English, Italian and Spanish cartridges'
are the French ones moved by their shift (`tools/port_addresses.py --from ie1`: 0x560, 0x200 and 0x120 lower, every
reference agreeing; the scene manager, on the heap, moved the same way as the match bot does), not played.

Measured in a friendly match against Occulte (Silvia, in the club room, organises the friendly matches against the
teams already met; save at `StoryFlag` 4170, 11 against 11) with the match bot and memory reads:

| What | IE1 French | Notes |
|---|---|---|
| Match roster | `0x020E09E0`, `0xFC` bytes an entry | IE2's layout: +0xB6 team, +0xD0 the match stats, +0xE8 place, +0xEC order, +0xF0 flags, +0xF4 slot (0-15 ours, 16-31 the rivals, 32+ our bench; the rivals' bench has slots 27-31 and no place) |
| Places, orders | ov001 bss `0x0212B0A8` (0x20 a player), `0x0212C128` (0x90 a player) | the order's +0x1C holds the same actions as IE2's (`0x0E`, `0x2D`, `0x2F`, `0x02` runs, `0x18`/`0x19` dribbles, `0x1B` a shot, `0x10`/`0x11` passes, `0x0A` our controlled player) |
| Keepers | flag `0x80` of +0xF0 | a rival keeper is not always slot 16 (Shuriken's is 26, `tools/bot/ie1_match.py`): IE1 finds the keepers by the flag (`NTR_MATCH_KEEPER_FLAG`) |
| Ball | `0x020C4E80` | +0x48 the holder (roster index) |
| Play screen | scene manager `0x02197960` + 0x80, class `0x02129AF4` | as `ie1_match.py` PLAY; no pointer to the manager was found in main's bss |
| Field | goal lines at y 30 and 733, goals' middle x 307 | the keepers stand at y 44 and 719 at the kick-off; IE1's field is longer than IE2's (22 to 698): the places sent stay 18 px inside the lines |
| Routines | `MatchStats_Reset` `0x02081B44`, ShotChance `0x0206F09C`, PassScore `0x020678D0`, PassTarget `0x020674F8`, TeamMember `0x02079E90`, ShotZone ov087 `0x0217EDD8` | read the same roster and order offsets as IE2's (the generated code compared); the ShotZone hook was seen answering in the match |

### Measurements (IE1)

The protocol of the IE2 measurements: the match bot plays the friendly match against Occulte from a savestate in
the club room (before Silvia sets the match up, so that the stats are computed under the level), 9 000 frames from
the kick-off, started 0, 40 and 80 frames apart, at each level; every 100 frames the bot's log gives the ball's
place and its holder (89 or 90 samples a run). "Near our goal" is the last 160 px before our goal line (733), "our
half" past the middle of the field. Same build for every run (2026-12-22).

| Level | Goals against (3 runs) | Ball near our goal | Ball in our half | Bot holds the ball | Rivals hold it |
|---|---|---|---|---|---|
| Normal | 1, 0, 0 | 63, 43, 41 | 78, 84, 85 | 34, 46, 43 | 23, 35, 34 |
| Hard | 1, 1, 1 | 30, 30, 31 | 63, 63, 62 | 41, 38, 38 | 25, 32, 26 |
| Expert | 2, 1, 1 | 48, 24, 30 | 79, 53, 61 | 26, 29, 40 | 27, 32, 17 |

The bot scored in none of them. Normal is the original game (the level touches no order and no stat). Hard and expert
concede more goals (3 and 4 in 3 runs, against 1); the ball sits less near our goal than in normal: the rivals,
quicker and stronger with their stats, take the ball and score rather than keeping it in front of our goal.

An earlier set, from a savestate taken after the match was set up (the stats were the normal ones: the orders
alone), gave: hard 0, 0, 0 goals against (ball near our goal 62, 63, 61), expert 2, 2, 2 (55, 53, 54). The orders
alone make expert harder; with the stats, hard concedes too.

### The field of the match (every cartridge)

The game keeps the field of the match on now, in 1/4096 of a pixel: left, top, right, bottom, then its goals, boxes and
penalty spots. IE1 `0x020C541C`, IE2 `0x020C4E1C` (the ball `+0x59C` and `+0x4DC`), IE1 Japan `0x020F0C1C`
(`NTR_MATCH_FIELD`). Read in the games on 2026-12-23: a stadium 76, 30, 538, 738 (IE2), the school's field 64, 25, 447,
614 (IE1 Japan), a street battle 64, 25, 448, 375 (IE1 French). The difficulty uses it for the goals and the limits of a run;
before, it took a stadium's goals everywhere, so on a smaller field the rivals ran and shot towards a wrong place.

### IE1 Japan

A player of the match is 0x188 bytes, with his place (`+0xC0`), order (`+0xE8`), flags (`+0x17C`: `0x20` ours, `0x80`
keeper) and team (`+0xAA`) in himself. The play screen says that the ball is in play at `+0x1C` (Europe `+0x20`). The
rival's shot is decided in one roll (`0x0205DA08`): there is no ShotChance to hook, only the shot zone, the pass score and
the pass target.
