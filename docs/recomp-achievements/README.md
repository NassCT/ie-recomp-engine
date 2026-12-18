# Recomp Achievements Lists

These files define IE Recomp's achievement sets in the [Recomp Achievements](https://github.com/elripalda/RecompAchievements) format (`source: "events"`, format 1) for RecompLauncher:

- [`ie2firestorm.json`](ie2firestorm.json) — *Inazuma Eleven 2: Firestorm* (FR `BEEF`, EN `BEEP`, IT `BEEI`, ES `BEES`, 23 achievements)
- [`ie2blizzard.json`](ie2blizzard.json) — *Inazuma Eleven 2: Blizzard* (FR `BEBF`, EN `BEBP`, IT `BEBI`, ES `BEBS`, 23 achievements)
- [`ie1.json`](ie1.json) — *Inazuma Eleven* (FR `YEEF`, EN `YEEP`, IT `YEEI`, ES `YEES`, JP `YEEJ` Preview, 22 achievements)

They are generated from `config/<game>/achievements/achievements.json` (localized in all 6 project languages `en`/`fr`/`it`/`ja`/`es`/`de`) by `tools/recomp_achievements.py` so every event name matches the engine's built-in achievement IDs.

## Regenerate and check

```sh
python3 tools/recomp_achievements.py
python3 tools/recomp_achievements.py --check
```

## Local Test Mode (without RecompLauncher)

Run the game outside RecompLauncher with `RL_ACH_TEST` pointing to one of these lists:

```sh
RL_ACH_TEST=docs/recomp-achievements/ie2firestorm.json ./ie2
```

Every event, save load, casual marker, and rich presence update is printed to `stderr` and written to `rl_achievements_test.log` (override with `RL_ACH_TEST_LOG`). Any event name absent from the list is flagged with `PROBLEM`.

## Publishing on RecompLauncher

RecompLauncher hosts the live achievement lists on `recompstore.com/hub` (under PC recomps › Achievements). Do not publish the lists until a release containing this runtime change has shipped to players. If the catalog slug assigned by RecompLauncher differs from `ie-recomp`, update the `"game"` prefix (`<slug>--ie2firestorm`, `<slug>--ie2blizzard`, `<slug>--ie1`) when uploading.
