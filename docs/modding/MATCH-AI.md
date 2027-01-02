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
| Match roster | `0x020E0300`, `0xFC` bytes an entry, up to 132 | One entry per player of both teams, bench included. Our bench stands between the two teams (and each match played without leaving the game puts its rivals 11 entries further: the 15th, the 26th, ... the 70th), so a player's rank in it is not his slot: the pointers at +`0x81F0` go by slot |
| Places | ov001 bss `0x0212BEA8`, `0x20` bytes a player | x, y, z (1/4096 of a pixel); +0x0C an angle (probably where he faces) |
| Orders | ov001 bss `0x0212CF28`, `0x90` bytes a player | +0x00 x, +0x04 y: **where the player runs to**; +0x1C the state of the order |
| Ball | `0x020C4940` | x, y, z; +0x0C–0x14 the previous place; +0x48 the holder: a **slot** (+0xF4 of his entry, -1: none), not a rank in the roster |
| Radar | `*0x020E9378` (`0x02269F00`), `0x40` bytes a slot | A copy of x, y every few frames for the bottom screen's map (slots 0-15 ours, 16-31 the rivals') |
| Play screen | scene manager `0x0219B920` + 0x80, class `0x0212A908` | Its word +8 is 4 and its byte +0x20 is 1 in open play (`tools/bot/ie2_match.py` PLAY) |
| Score | `0x020CA408` (ours, theirs) | `NTR_MATCH_GOALS_REAL` in `runtime/src/game_ie2fr.h` |

### A roster entry

| Offset | Size | Meaning |
|---|---|---|
| 0x00 | 32 | The player's name (game letters); `???` for a rival the story has not named yet |
| 0x94 | 2 | FP now (goes down as he runs, up when he rests) |
| 0x96 | 2 | TP now |
| 0x98 | 6 × 2 | The ids of his six techniques (0: none); their levels at 0xA4 |
| 0xAA | 1 | His level |
| 0xD0 | 0x16 | The match stats: two halfwords and their resets (+0x04, +0x06), then at **+0x08 the 7 stats the match uses** and at **+0x0F the 7 base stats**, in the order of `unitstat.dat` 0x10: kick, body, guard, control, speed, guts, stamina (not checked in a match apart from kick; as `units.dat`, [`IE2-DATA.md`](IE2-DATA.md)) |
| 0xE8 | 4 | Pointer to the player's place |
| 0xEC | 4 | Pointer to the player's order |
| 0xF0 | 2 | Flags: 0x40 the game plays him, 0x80 he keeps the goal |
| 0xF4 | 2 | Slot: 0-15 the player's team, 16-31 the rivals, 32 and more the bench. The keeper is not always 0 or 16 (ours is slot 8 in the last chapter's match): use the flag |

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
  first roll on the **levels** (+0xAA): a keeper the game plays, more than 6 levels above the shooter, saves outright
  5 % of the shots, 8 % above 8, 10 % above 10, 20 % above 12, 30 % above 14, 40 % above 16, 50 % above 18, 90 % above
  20; a shooter the game plays scores outright by the same table (from 6). The powers are compared only after that. The
  same code in IE1 (ov087). Read in the code and seen in matches: shots stronger than the save, held.
- Field duels (the duel screen, match state `0x0B`): `0x02076570` (main) calls `0x02076280`, which takes the
  power of both commands with `0x0206A130` (match, player, command, type): type 1 for the holder's basic command,
  3 for the defender's (see "The commands of a duel").
- Tackles: a rival takes the ball by meeting the holder (a duel, or `0x0217D12C`/`0x0217D59C` when the ball
  is loose); there is no separate "tackle" decision for the rivals in the routines above.
- Keepers: their command against a shot is in "The commands of a duel"; where they stand was not looked at.

### The commands of a duel

Found on 2026-12-23. The side the game plays takes its command in three routines, `(match, side, out)`, and the
command's id is written to `out`:

| Routine | IE2 French | IE1 French |
|---|---|---|
| Field duel, attack or defence | `0x02076058` | `0x02074F90` |
| Shot, and the keeper's answer | ov015 `0x02144D18` | ov015 `0x02143500` |
| The keeper alone (our shot) | ov015 `0x02145F58` | ov015 `0x02144758` |
| The techniques he can take now (TP, partners near) | `0x020750A8` | `0x02074210` |
| His chance to take one | ov094 `0x02182E58` | ov087 `0x0217EF48` |

**The cartridge does not compare anything.** It rolls the chance of a technique and takes one at random; without
one it tosses a coin between the two basic commands, although the second is 15 to 20 points stronger:

| Role | Basic commands | Difference |
|---|---|---|
| Attack | `0x03` (`0x01` in the air), `0x02` | +15 for `0x02`, 5 % of fouls |
| Defence | `0x0A` (`0x0C` in the air), `0x0B` | +20 for `0x0B`, but 15 % of fouls instead of 5 |
| Shot | `0x14`, `0x15` (`0x16`, `0x17` in the air) | +20 for the lob `0x15` |
| Keeper | `0x1E`, `0x1F` | +20 for `0x1F`, which lets the ball go |

A command's record (0x1C bytes, table at `[0x020E8720 + 0xC1C]`; IE1 `[0x020E8E00 + 0xBB8]`) holds its category
(5 to 8: a technique), its foul chance (+1) and its TP (+4). `Match_DuelPower` adds the players' stats, the command's
points and a roll whose lowest value and width depend on the type (table at +0xC28, IE1 +0xBC4). The story imposes a
command with the order's +0x32 (`0x1FF`: always a technique; Legend does not count this one) and a shot with the byte `0x020E8720 + 0x119CE`.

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
| Hard | `hard` | Pressing (1 rival on our holder), marking (3 of our forwards), 1 rival on a loose ball, 1 run ahead when they have the ball; base stats +10 %, and at least 90 % of our team's |
| Expert | `expert` | Pressing by 2, marking of 4 (closer, 18 px goal-side instead of 26), 2 on a loose ball, 2 runs ahead; base stats +80 %, and at least 150 % of our team's (2026-12-26; +40 % and 120 % before) |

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
  - Not changed: tackles, where the keepers stand.
  - `NTR_MATCH_LOG=1` logs every answer changed.
- **Commands of the duels** (since 2026-12-23, on): after each of the three routines above, a rival compares the
  chances of the commands he can really take, with the game's own power routine at its mean, against what the
  opponent may answer (his two basic commands and his best technique; never the command being chosen on the bottom
  screen). `match_choose_command` weighs the chance to win, the fouls (more in his own area), the TP and, for a
  keeper, a ball not held. He spends TP on a technique only when it adds enough: 5 % for a shot or a save, 10 % on
  the field (hard 15 and 30 %), 2 % when the game's roll already asked for one. Left alone: a command the story
  imposes, the story's shots, the players the game does not play. `NTR_MATCH_DUELS=0` gives the game's choice back.
- **Stats:** a hook after `MatchStats_Reset` (`0x02083760`, the same in every IE2 cartridge) scales a rival's base
  stats by 110 or 180 % (at most 255) after the game's copy; the bonuses are added on top as usual. Our players are
  never changed. A percentage of a small team is nothing for players of level 99 (18 becomes 21, against 66), so the
  rivals' stats are also scaled, stat by stat, until the mean of their eleven is at least 90 or 150 % of ours (base
  stats, without the bonuses); the gaps between them stay. Not in the Japanese IE1: the percentage alone there, and a level chosen during a match counts from the next one. In IE1 the game calls `MatchStats_Reset` (`0x02081B44`) only while a match is set up (13 times
  for a rival between Silvia's menu and the kick-off, never in 5 500 frames of play): the
  rivals' team is not all there yet, so the first frame of play completes the stats. The byte at +0x16 of the stats, 0
  in the game, says how they were made: a level chosen during a match counts at once, both ways, bonuses kept, and
  normal gives the game's bytes back (a few points off at most, for that match, if a substitution changed a team's
  mean in between or a stat was at 255). (It was a generated hle hook of `config/ie2fr/hle.tsv` before; the runtime hook works on every
  cartridge without regenerating the code.)
- **Stateless:** read again from memory every frame; savestates, rewind and scripted runs see the same thing.
- **Online, or with a second player linked (`wm_link`):** always normal (fair play). Online the setting is not shown (it is among the port features of the General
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
| IE1 Japanese (`ie1jp`, Preview) | another build | own addresses, see "IE1 Japan" below; not measured, without the commands of the duels |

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

`NTR_MATCH_TUNING=pressers,markers,gap,chasers,runners,percent,share[,goal]` replaces the tuning of hard and expert, to measure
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
off by default; hard and expert are the orders and stats, as measured above. The next lead, the duel
commands and the techniques of the rivals, was the good one: see below.

### Trials of duels (2026-12-23, roadmap 4.6)

A match gives a handful of duels in 9 000 frames: far too few to compare two ways of choosing a command. A build with
`-DNTR_MATCH_TRIAL` (measurements only, never in a game we give) plays `NTR_MATCH_TRIAL=n` duels of each kind at
the first field duel of a match, between every rival and every one of our players, at each level: the game's own
routines pick the rival's command and roll both powers, and nothing is kept. The stats are those of the level the
match was set up with (here normal), so the numbers show the **choice** alone. "Coin toss": our player takes one of
his two basic commands at random; "good": he chooses as well as the engine can.

Won by the rivals, %, 6 matches of the story on IE2 French (chapters 4 to 8 and 10):

| Rivals' duel | Duels a level | Coin toss: normal | hard | expert | Good: normal | hard | expert |
|---|---|---|---|---|---|---|---|
| Attack | 2 × 16000 | 57 | 70 | 71 | 43 | 52 | 54 |
| Defence | 2 × 16000 | 75 | 83 | 84 | 52 | 60 | 62 |
| Shot | 2 × 1500 | 44 | 60 | 59 | 21 | 30 | 29 |
| Save | 2 × 1280 | 98 | 100 | 100 | 76 | 91 | 91 |

One friendly match on IE1 French (Occulte, a team much weaker than the save's):

| Rivals' duel | Duels a level | Coin toss: normal | hard | expert | Good: normal | hard | expert |
|---|---|---|---|---|---|---|---|
| Attack | 2 × 3600 | 16 | 16 | 19 | 7 | 9 | 10 |
| Defence | 2 × 3600 | 20 | 26 | 28 | 6 | 8 | 8 |
| Shot | 2 × 300 | 5 | 24 | 22 | 0 | 0 | 0 |
| Save | 2 × 240 | 40 | 67 | 60 | 14 | 21 | 24 |

Hard and expert choose nearly alike: they differ in when TP is spent, and in the orders and the stats. A duel in a
trial costs no TP, so a real match, where the TP run out, gives a smaller gain for the techniques.

### Against a strong team, and even matches (2026-12-24)

The levels could not be felt with a strong team: 10 or 20 % of the rivals' own stats, whatever ours. Stretches of
12 000 frames from the kick-off, our side as in the next section, IE1 French, chapter 11, our players at level 99 (kick
66 against 18), 6 runs a level:

| Level | Rivals' kick | Goals for-against | Ball held by the rivals | Rivals' attack duels won |
|---|---|---|---|---|
| Normal | 18 | 10-0 | 35 % | 2 of 31 |
| Hard, before | 20 | 7-1 | 38 % | |
| Hard | 54 | 3-4 | 54 % | 14 of 34 |
| Expert, before | 21 | 3-1 | 45 % | |
| Expert | 72 | 0-8 | 70 % | 24 of 28 |

Even matches (IE1 chapter 2, IE2 chapters 5 and 8), trials of duels of at least 1 350 attacks and defences a level in each match, each level now with its own
stats. Won by the rivals, %, mean of the three matches:

| Rivals' duel | Coin toss: normal | hard | expert +20 % | expert +40 % | Good: normal | hard | expert +20 % | expert +40 % |
|---|---|---|---|---|---|---|---|---|
| Attack | 41 | 53 | 57 | 62 | 29 | 40 | 42 | 45 |
| Defence | 75 | 83 | 86 | 88 | 58 | 67 | 71 | 74 |
| Shot | 28 | 54 | 56 | 61 | 10 | 14 | 19 | 20 |
| Save | 97 | 99 | 100 | 100 | 82 | 90 | 91 | 92 |

Expert at +20 % was too close to hard: it is +40 % since. **Normal**: the 4 MB of RAM after 12 000 frames are the same
before and after, in 4 runs (IE1 chapter 11 and IE2 chapter 5, two seeds each).

### Whole stretches of match, before and after (2026-12-23)

Our team is played by the game's own AI (flag 0x40), with basic commands picked at random in the duels; the random
generators get a seed, the same for both versions; 9 000 frames from the kick-off, cutscenes included (about 2 000
of open play, not a whole match). The states were made at each level, stats included. "Before" is `dev` without the choice of commands
and without the two fixes of the holder and the keepers; both changes are measured together.

| Match | Level | Runs each | Goals for-against, before | after | Lost, before | after | Rivals' shots, before | after |
|---|---|---|---|---|---|---|---|---|
| IE2, chapters 5, 7, 8, 10 | Expert | 22 | 0-23 | 0-31 | 15 | 20 | 30 | 39 |
| IE2, chapter 5 | Hard | 2 | 0-2 | 0-2 | 2 | 2 | 3 | 2 |
| IE1, friendly against Occulte | Expert | 7 | 7-0 | 6-1 | 0 | 0 | 1 | 2 |
| IE1, the same | Hard | 2 | 2-0 | 3-0 | 0 | 0 | 0 | 1 |

The rivals' field duels won in the 22 IE2 runs: 123 of 144 before, 133 of 150 after. Expert goes the expected way,
but the gap is within what chance can give over so few runs; hard has too few to say anything. The evidence for the
choice itself is the trials above. Our side here never dodges, marks nor saves its TP: a person does better.

**Normal** was compared bit by bit: in 5 runs (IE2 chapters 5, 7 and 10, IE1 twice) the 4 MB of RAM after 9 000 frames
are the same before and after.

### Measured again on the finished code (2026-12-24)

The same trials, 20 rounds, on IE2 French (chapters 5, 7 and 10) and in the last story match of IE1 French (chapter 11,
a team much weaker than the save's). Won by the rivals, %:

| Rivals' duel | Duels a level | Coin toss: normal | hard | expert | Good: normal | hard | expert |
|---|---|---|---|---|---|---|---|
| IE2, attack | 2 × 7600 | 61 | 71 | 72 | 46 | 54 | 55 |
| IE2, defence | 2 × 7600 | 77 | 84 | 86 | 54 | 62 | 63 |
| IE2, shot | 2 × 700 | 51 | 67 | 65 | 30 | 40 | 39 |
| IE2, save | 2 × 640 | 98 | 100 | 100 | 80 | 91 | 92 |
| IE1, attack | 2 × 3600 | 14 | 15 | 17 | 7 | 9 | 11 |
| IE1, defence | 2 × 3600 | 29 | 37 | 39 | 8 | 10 | 10 |
| IE1, shot | 2 × 300 | 9 | 24 | 22 | 0 | 0 | 0 |
| IE1, save | 2 × 240 | 40 | 62 | 63 | 12 | 21 | 24 |

Stretches of 9 000 frames in Expert, with only the choice of commands switched (`NTR_MATCH_DUELS=0` or `1`), four
random seeds each:

| Match | Goals for-against, without | with | Field duels won by the rivals, without | with |
|---|---|---|---|---|
| IE2, chapter 5 | 0-6 | 0-4 | 22 of 27 | 22 of 28 |
| IE2, chapter 10 | 0-6 | 0-6 | 18 of 18 | 17 of 19 |
| IE1, chapter 11 | 3-0 | 1-0 | 6 of 34 | 10 of 40 |

A stretch has about ten duels: no difference can be told from chance there. In these matches the rivals win most of
their duels anyway; the choice weighs in closer matches, as the trials show.

The game's own formulas, called to weigh a command, leave its random generators alone and write only their own
temporary list (checked in 5 000 frames of a match of chapter 10).


### Expert made stronger (2026-12-26)

Expert was still too soft: a level 99 striker had 202 against 198 for a level 62 keeper. Its stats go from +40 % and at least 120 % of
our team's to **+80 % and 150 %**; Normal and Hard do not change. Stretches of 12 000 frames from the kick-off, our team moved and its
commands chosen as in Expert (without its stats), IE2 chapter 8 and IE1 chapter 11, 4 seeds, 8 runs a line:

| Our team | Level | Goals for-against | Expected goals | Rivals' duels won: attack, defence |
|---|---|---|---|---|
| Equal | Hard | 2-8 | 1.5-6.1 | 36 %, 68 % |
| Equal | Expert, before | 0-5 | 0.0-5.6 | 47 %, 75 % |
| Equal | Expert | 0-13 | 0.0-13.1 | 62 %, 79 % |
| Mean stat 90 | Hard | 7-4 | 5.1-1.1 | 48 %, 38 % |
| Mean stat 90 | Expert, before | 1-6 | 0.7-5.6 | 63 %, 61 % |
| Mean stat 90 | Expert | 0-17 | 0.0-14.0 | 83 %, 84 % |

Our side here never thinks ahead: a person passes round the duels and keeps his techniques.

The means of the teams say nothing of a keeper or a striker far above his own. In Expert only, a third rule (`goal`, 130 %): the rivals'
kicks are scaled so that their best shot (0.8 kick + 0.2 guts) is at least 130 % of our keeper's save (0.8 guard + 0.2 body), and their
keeper's guard likewise against our best shot. Base stats are compared: gear is not counted. Shots measured one by one, IE2 chapter 8, both teams set to the
stats of a level (no training, no gear), the ball given in front of the goal, goals out of 10 (9 in some cells of the last line):

| Our level, theirs | Their shot: Normal, Hard, Expert before, Expert | Our shot, their keeper rested: same order |
|---|---|---|
| 10, 10 | 7, 9, 10, 10 | 2, 1, 2, 0 |
| 40, 40 | 3, 9, 9, 10 | 5, 2, 0, 0 |
| 99, 99 | 5, 9, 9, 10 | 2, 0, 0, 0 |
| 99, 60 | 5, 9, 8/9, 9/9 | 2, 0, 0/9, 0/9 |
| 99 with a keeper at 150, 60 | 0, 0, 0, 10 (3 without the third rule) | |

A goal can still be scored: with their keeper out of technique points, our striker scored 20 times out of 20 in Expert (1 out of 20 when he is
rested). He is to be tired first. A whole match won in Expert is still to be tried by hand.

### Rules that can be changed, a trial (2027-01-01)

Not in the menu, IE1 and IE2 in their European cartridges: under `[game]` in the settings file,
`match_rules = luck 0, elements 200` (or `NTR_MATCH_RULES="luck 0, elements 200"`), read when the game starts. Each number is a
percentage of the game's own rule, from 0 (the rule is out) to 300; what is not named stays the original. Both teams follow them.

| Rule | What it scales | In the game |
|---|---|---|
| `luck` | the dice added to the power of a duel | as wide as the kind of duel says |
| `elements` | what the stronger element gains and the weaker one loses, and the bonus of a technique of the player's own element | entries 5 and 6 of the list of bonuses |
| `tired` | what a player under 20 % of his FP loses in a duel | 30 % of his power |
| `levels` | the gap of levels with which a stronger player may win a shot without any comparison | only for a player the game plays; from a gap of 6: 5 %, to 90 % from 20 on |
| `shot_range` | from how far a player may shoot, and where a shot starts to lose power | the match's own range |

`runtime/src/match_rules.cpp` puts hooks around the game's own routines, and none at all without the setting. Off online and
with a second player. A savestate made with changed rules is to be loaded with them. The rules were read in the source found again for IE1's match (`tools/source_check`); IE2's
routines are the same code at other addresses. Seen in matches: the French IE1 and the French IE2 (each rule changes the match; without
the setting the pictures and the sound are those of the build before), and the English ones (`YEEP`, `BEEP`: the same keys with
`luck 0` and `elements 300` make another match; without the setting, two runs give the same pictures). Italian and Spanish have their
addresses from `tools/port_addresses.py`, every reference agreeing, and were not played. The Japanese IE1 has other structures: the setting does nothing there.

### Chained shots, a trial (2027-01-01)

Not in the menu, IE1 and IE2 in their European cartridges: `chain_shots = 1` under `[game]` in the settings file, or
`NTR_CHAIN_SHOTS=1`, read when the game starts. A team-mate on the way of a shot may play his own technique on it, as in IE3.
`runtime/src/match_chain.cpp`; no hook at all without the setting. Off online, with a second player and in a replay.

- **Who**: the nearest player before the goalkeeper in the cone of the shot, the game's own (10 to 20 px wide at the shooter, then
  12 to 18 degrees on each side), rival or team-mate. The team-mate is where he could shoot from, has the points and one of IE3's
  chain techniques: the 23 of its 37 that IE1 and IE2 have, under the same numbers (`match_chain_allowed`).
- **What happens**: the game's screen for an answer to a shot opens for him; the return button lets the ball go, to a rival or another
  team-mate further on. A chain never fails. He pays his technique and shoots at the goal with it alone, and the search starts again from him: several may follow, and a
  rival further on may still block. The rivals chain too; the game rolls their choice as it does for an answer.
- **IE1**: its code, pictures and data have long shots (T) and answers to a shot (B), and the game never turns them on (see
  `IE2-DATA.md`). The trial turns them on too, for both teams. Long shots also wait for bit 3 of 0x1E of the match's record in
  `games.dat`, which 4 of IE1's 512 records have: the trial gives them to the matches of 11. Their button says S in IE1.
- **On the screen**: the button keeps the letter B, which is part of the picture, and the hint line stays empty: the picture of
  "pick a shot" is not in video memory there. The top screen shows the team-mate on the rivals' side. Our own match display shows his
  technique with the letter C and "let it through"; its portrait is still the shooter's.
- **A tap on the goal** is a pass when a team-mate is within 8 px of the line (`0x02068FE4`, the original's rule): the chain needs him a
  little aside.
- **Checked** in matches of the French cartridges (2027-01-01): a chain and a goal in both, its replay, a rival who blocks the chained
  shot, a refusal then the rival's block, two team-mates, rivals who chain (IE2); in IE1 a long shot and a block. Without the
  setting, the same inputs give the same 4 MB of memory and the same pictures as the build before. A whole
  story match was played in each French game with the setting on (five chained shots in IE2, six in IE1, both halves, up to
  the end of the match), and chained shots on the English, Italian and Spanish cartridges of IE1 and IE2 Firestorm. Not
  played: Blizzard, a shoot-out.

### Legend, a trial (2026-12-25)

A fourth level, not in the menu: `[game] match_difficulty = legend` (or `NTR_MATCH_DIFFICULTY=legend`), IE1 and IE2
in their European cartridges; on the Japanese IE1 it is Expert. Same stats as Expert, other orders (`match_brain.cpp`):

- **With the ball** the holder shoots, passes or runs by the ground gained, the time before a tackle and the
  chance the game's own formulas give a shot; his team mates run into free lanes.
- **Without it** two men meet the holder where he will be, one covers the shot, the others mark in front of the
  receivers, first the best shooters and those who get the most passes.
- **Score and clock**: behind, more men up and earlier shots; ahead near the end, the reverse.
- **TP** are priced by the duels still to come; **habits** (plain, strong or technique, by role) weigh the answers.
- It never reads a command before both are chosen, and never touches the score.

Facts it rests on: a free player runs 0.70-0.75 px a frame, the holder 0.57, a pass 2; without it no pass was ever cut.
FP fall by about 5 in a match and the rivals' bench is weaker: no substitutions.

**What a shot loses with the distance** (2026-12-31). Before the shooter's power is compared with the keeper's
(`Match_ResolveDuel`), it is changed by a percentage the kick stored in the match (`+0x119CC`, IE1 `+0x11900`). The routine
that stores it is `0x02070BE4` on the French IE2 and `0x0206FBD0` on IE1, the same code: with `part` the distance to the goal in
hundredths of the player's range (`SHOT_RANGE`),

| Distance | A shot | A technique made for long shots (category 7, bit 0 of `+0xF`) |
|---|---|---|
| within the range | (75 - part) x 0.8 %: +60 on the line, 0 at three quarters, -20 at the edge | the same |
| one to three ranges | -part / 5 % | -20 - (part - 100) / 10 % |
| three to four | -80 - (part - 300) / 5 % | the same as above |
| further | 0 | -50 % |

`match_shot_bonus` has it, checked against the game's own value at every shot of six matches of IE2 (equal, or one off: the
game measures from the ball, the port from the player). Without it Legend shot more than Expert, from too far, and scored no more. It
now weighs its shot now against one from nearer or from a team mate. Hard and Expert do not use it: they are unchanged.

Even teams (`tools/bot/match_levels.py`, the same stats and levels on both sides, whole matches, Legend on each side in turn,
other random numbers for each):

| Legend against Expert | Matches | Won, drawn, lost | Goals | Shots | Expected goals | Goals ahead a match |
|---|---|---|---|---|---|---|
| IE2, without the distance | 32 | 11, 15, 6 | 13-8 | 70-42 | not comparable | +0.16 +/- 0.15 |
| IE2, with it | 34 | 12, 19, 3 | 12-3 | 63-38 | 34.1-14.5 | +0.26 +/- 0.11 |
| IE1, with it | 16 | 3, 9, 4 | 4-5 | 27-27 | 13.1-13.2 | -0.06 +/- 0.17 |

So Legend is the better team on IE2; IE1 is below. The expected goals are about twice the goals. About a quarter of the matches stop on the game's block question, which nobody answers while the game plays our
team: they are left out. `NTR_MATCH_BRAIN="name=value,..."` changes one number.

Other settings on the same matches, kept out because nothing shows they are better: shoot only at 0.4 (IE2 10-1 against 9-0 on 17
matches, IE1 4-5 against 4-5 on 16); on IE1 no waiting for a nearer shot, `later=0,shoot=0.3` (6-4 against 4-5 on 15, within chance).

**IE1's star** (2027-01-01). In most of IE1's story matches one rival, who takes many of the shots, has `0x1FF` in his order's
+0x32: always a technique. It was taken for a move the story imposes, so under Legend the game still played him: 51 decisions
in one match of chapter 7. Legend now plays him as the others; Hard and Expert leave him alone, as before.

Legend as the rivals, as a player meets it, against our team at Expert (IE1, chapters 5 to 9, seeds 2 to 5; the rivals' side is
the better one, hence the line of Expert against itself):

| Rivals | Matches | Won, drawn, lost | Goals | Shots | Expected goals | Goals ahead a match |
|---|---|---|---|---|---|---|
| Expert | 20 | 12, 5, 3 | 16-5 | 55-34 | 25.6-12.0 | +0.55 +/- 0.27 |
| Legend, the star left to the game | 19 | 11, 3, 5 | 17-5 | 60-20 | 30.3-8.9 | +0.63 +/- 0.30 |
| Legend | 20 | 11, 7, 2 | 14-3 | 52-19 | 30.7-5.2 | +0.55 +/- 0.18 |

Match by match, Legend has 0.59 +/- 0.29 more expected goals ahead than Expert and allows half the chances, but **as many goals**:
on IE1, at even teams, it is not shown to be harder to beat. Its near-certain shots go in about half of the time. Part of it is
the keeper: he takes his technique nearly each time he has one, and the chance weighs it at 0.4. With 0.85 the expected goals
fit (IE1: 18.6 for 16 goals in 20 matches, +0.60 +/- 0.20) but nothing more is won, and IE2 looks worse (3-0 in 10 matches, 8-1 in 11
with 0.4): not kept alone.

**Shots that tire the keeper** (2027-01-01). Once the chance is right the brain shoots less, and the keeper keeps his TP. So a
shot is now also worth the part of his TP it is likely to cost him (half of it at the start of the match, nothing at the end:
`drain=0.5`), his technique is expected (`technique=0.85`), and waiting for a better shot counts less (`later=0.6`). Rivals
against our team at Expert, whole matches, IE1 chapters 5 to 9 (seeds 2 to 9) and IE2 chapters 4 to 8 (seeds 2 to 5):

| Rivals | Matches | Goals | Shots | Expected goals | Goals ahead a match |
|---|---|---|---|---|---|
| IE1, Expert | 40 | 26-13 | 103-69 | 48.4-24.1 | +0.33 +/- 0.17 |
| IE1, Legend before | 40 | 28-11 | 95-43 | 56.8-18.6 | +0.42 +/- 0.17 |
| IE1, Legend now | 40 | 36-9 | 109-42 | 41.6-9.3 | +0.68 +/- 0.18 |
| IE2, Legend before | 12 | 7-1 | 29-9 | 15.9-2.0 | +0.50 +/- 0.19 |
| IE2, Legend now | 13 | 13-1 | 41-15 | 14.5-2.0 | +0.92 +/- 0.37 |

IE2's other 7 and 8 matches (of 20 each) stopped before the end and are left out. A shot with little chance is now taken
more often early in a match, when it costs the keeper a technique: that is meant, and measured above as a whole.

(Expected goals are not comparable between "before" and "now": the keeper's technique counts more.) On the same IE1 matches Legend
is now 0.35 +/- 0.17 goals ahead of Expert, about two standard errors: likely better, not proven. On IE2 it is no worse
(+0.17 +/- 0.24). It was tried by the bot only.

**Normal is the original game** (2026-12-31): one match of IE2 (chapter 5) and one of IE1 (chapter 7) were played with the same
inputs by this build in *Normal* and by a build whose `match_ai_frame` and `match_ai_install_hooks` return at once. The whole main
RAM (4 MB) was the same at each of the 61 checks, one every 300 frames, goals included. In *Expert* the same check differs from
the first one, so it does see a change.

Left to do: a trial by hand, the menu, the Japanese IE1. On IE3 (the 3DS engine) only the runs of the team are ported.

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
| Ball | `0x020C4E80` | +0x48 the holder (his slot) |
| Play screen | scene manager `0x02197960` + 0x80, class `0x02129AF4` | as `ie1_match.py` PLAY; its pointer is `0x020C4B30` |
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

Two differences with Europe:

- The ball names its holder by his **index** in the roster (a player has no slot here), as the button play reads it.
- The commands of the duels are **not chosen** by the port: the addresses of the three routines and of the power
  formula are not known in this build. Hard and Expert keep the orders and the stats.
