# Randomizer (IE2 and IE1)

*[Français plus bas](#randomizer-fr).*

`tools/ie_randomizer.py` turns a seed and a few options into a normal data mod for *Inazuma Eleven 2* (every
European cartridge of [`IE2-DATA.md`](IE2-DATA.md)) or *Inazuma Eleven* (`YEEF`, `YEEP`, `YEEI`, [`IE1-DATA.md`](IE1-DATA.md)):
the special techniques players learn, the opponents' teams, their formations and kits, the shops and the
recruitment costs are shuffled, and the story stays finishable. Roadmap 4.3.

```sh
python3 tools/ie_randomizer.py build/ie2fr.pak mods/Randomizer --seed hello           # IE2 (or the .nds)
python3 tools/ie_randomizer.py build/ie1.pak mods/Randomizer --seed hello            # IE1
python3 tools/ie_randomizer.py build/ie2fr.pak mods/Rando --seed hello --no-shops --chaos-levels
python3 tools/ie_randomizer.py build/ie2fr.pak mods/Rando --seed hello --spoiler spoiler.txt
python3 tools/ie_randomizer.py --list-options
```

## What it writes

A mod like any other ([`MODS.md`](MODS.md)): `mod.ini` (name `Randomizer <seed>`, the cartridge's game codes),
`.bps` patches in `files/` (none of the game's data), and `randomizer.json`:

```json
{"tool": "ie_randomizer", "version": 2, "seed": "hello", "options": {"techniques": true, "...": "..."},
 "game": "BEEF", "changed": {"players": 1697, "teams": 301, "shops": 24, "transfer_prices": 114, "search_prices": 226}}
```

The same cartridge, seed, options and `version` always give the same mod, byte for byte: players share a **seed**,
and everyone makes the mod from their own cartridge. Each part (techniques, opponents, kits...) draws from its own
generator (seed + the part's name), so turning one option off leaves the others as they were with that seed.
`--spoiler` writes everything that changed (technique by technique, team by team) to a file: keep it out of the mod,
it names the game's players. `--mod` randomizes over another mod (a translation, a balance mod).

## Options

| Option | Default | What it does |
|---|---|---|
| `techniques` | on | Shuffles the special techniques the players learn |
| `same_element` | off | A technique is replaced by one of its own element |
| `raimon_techniques` | on | Raimon's players are shuffled too (not what they know at level 1) |
| `opponents` | on | The opponents' players are replaced by players of the same position and strength |
| `keep_captains` | on | The opponents' captains stay |
| `formations` | on | The opponents get another 11-a-side formation of the game |
| `kits` | on | The opponents wear another team's kit |
| `shops` | on | The shops' items move between shops |
| `recruits` | on | The stats of the players you can recruit are shuffled (same position) |
| `recruit_costs` | on | Recruiting costs ×0.5 to ×1.5 (levels unchanged) |
| `chaos_techniques` | off | Any technique anywhere (catches still go to goalkeepers) |
| `chaos_opponents` | off | Opponents' players of any strength |
| `chaos_elements` | off | Every player but Raimon's gets a random element |
| `chaos_levels` | off | Each match's opponent level ×0.7 to ×1.3 |
| `chaos_kits` | off | Raimon's kit too |

On the command line: `--shops` / `--no-shops` and so on (`_` becomes `-`); `--options file.json` reads a JSON of
options first.

## How the game stays finishable

The randomizer only rewrites fields that `ie2_data.py` already applies and that were checked in the game (the
tables' pages above). On top of that:

- **Techniques.** Only the special techniques of one player move (types shoot, block, dribble, catch, skill).
  Techniques of two or three players, the ones another technique needs on a partner (`partner: {"technique": n}`,
  "Tornade de feu" for "Tornade du dragon") and the slots learnt by an event or a manual (level 100) stay. The slots
  are shuffled inside groups of the same kind and power tier (three tiers by rank of power inside each kind; skills
  are one group), at the same learning level: the game keeps exactly the same techniques, as many shoots of each
  tier as before, and each one is learnt at the level where a technique of its strength was. Goalkeepers keep
  catches. A player never learns the same technique twice (swaps inside the group). Raimon's players keep what they
  know at level 1, which the story's first scenes and the tutorial matches use.
- **Opponents.** A player of an opponent's team is replaced by one of the same position, taken among the players
  who already play in some team of the game (so they have a model, a portrait and a kit), within a tenth of that
  position's players in rank of strength (sum of the 7 stats at level 99). The match's level, rule, field, script and
  the opponent filter (`games.dat`) do not change, so the difficulty curve of the story is the game's. Raimon's
  players never join an opponent. The captain stays (the talks before and after a match may name him). Shirt numbers stay.
- **Formations.** Only formations whose name is numbers ("4-4-2"), with 11 places, one goalkeeper and as many
  defenders as the first number (21 to 23, with unknown roles, are left out), and only for teams that play
  11-a-side matches: the 4 against 4 matches take their formation from the rule. And only those that
  leave at most one more player out of his position than the team's own (version 2: before, defenders could end up in attack).
- **Kits.** Another team's kit record (`team.pkb` 0x26), never Raimon's.
- **Shops.** An item takes the place of an item of the same kind (boots with boots, manuals with manuals), so a shop
  sells what it sold, from other shops (food and drinks are the same in every shop of IE2); keys and story items stay; no shop sells an item twice. Prices do not change.
- **Recruits.** Players you can recruit (a price line other than 255, not Raimon) swap their FP, TP and stats with
  another of the same position; names, looks, elements, techniques (see above) and the level they join at stay.
  Recruitment costs (HeadhuntData, ScoutData) ×0.5 to ×1.5, rounded to 5; the story's own line (cost 1) stays.

Checked in the game (seed `hello`, default options, French cartridge): from a new game with the route of
`test_ie2_match1.py`, the game boots, the mod loads (`[mods] Rando v1.0: 5 files, 0 overlays`), the first match
(record 35, team 70) is played against the new players in their new kit: in the duel at 14:10 Mark faces "Rocky"
(Rocky Black) instead of "Docker", and after the match the story goes on to the school yard (frame 70 000), as
without the mod.

On 2026-12-25, every chapter of both games was played for a moment from its own save with several seeds, default
options and all the chaos options together (`tools/bot/chapters.py --mod mods/Rando --whole-match`): saving, loading,
talking, and the matches those saves lead to, played to their end. A save made without the mod keeps its players and
their techniques; the technique slots still empty fill up with the seed's, and stay so once the mod is turned off.

## Not yet

- Recruitable players by place (who is where: `usearch.dat` 0x2E to 0x34 are not understood yet).
- Technique manuals (`item.dat` value): the manual's name is its technique's, so a shuffle would lie.
- Names of opponents' teams, field and music of matches (possible with the current tools; kept for a chaos option).
- IE3: the 3DS tables are not mapped yet.

## In the launcher (next step)

A **Randomizer** card on the **Mods** page of the game (IE1, IE2), in Solo only (invisible in Multiplayer, like the
other mods):

1. **Seed**: a text field with a 🎲 button (a new random seed) and a copy button; a seed pasted from a friend fills it.
2. **Options**: the ten main switches in two columns, with one help sentence each (the table above), then a closed
   **Chaos** section with the five chaos switches and a warning in yellow ("the game can get much harder").
3. **Generate**: runs the tool with the player's cartridge (the launcher's own Python-free port, or the bundled
   tool), shows progress, then installs the mod as `Randomizer <seed>` turned on, and turns off any other randomizer
   mod (two randomizers would fight over the same tables).
4. **Spoiler**: a "Show spoiler" button, folded by default, opens the log in a window; never inside the mod.
5. A badge on the save of a randomized run ("Randomizer · seed hello"), and the seed in the Discord presence.
6. The 6 languages (en, fr, it, ja, es, de) for every label; the seed is never translated.

---

<a id="randomizer-fr"></a>
# Randomizer (IE2 et IE1) — français

`tools/ie_randomizer.py` fabrique, à partir d'une graine (*seed*) et de quelques options, un mod de données
ordinaire pour *Inazuma Eleven 2* (toutes les cartouches européennes) ou *Inazuma Eleven* (`YEEF`, `YEEP`, `YEEI`) :
les supertechniques que les joueurs apprennent, les équipes adverses, leurs formations et leurs tenues, les
boutiques et le coût des recrutements sont mélangés, et l'histoire reste faisable jusqu'au bout. Feuille de route 4.3.

```sh
python3 tools/ie_randomizer.py build/ie2fr.pak mods/Randomizer --seed salut
python3 tools/ie_randomizer.py build/ie1.pak mods/Randomizer --seed salut --chaos-elements
python3 tools/ie_randomizer.py --list-options
```

**Ce qu'il écrit.** Un mod comme les autres : `mod.ini`, des correctifs `.bps` dans `files/` (aucune donnée du jeu)
et `randomizer.json` (graine, options, version de l'outil, code de la cartouche). Même cartouche, même graine, mêmes
options : le même mod, à l'octet près. On partage donc une **graine**, pas un mod. Chaque partie (techniques,
adversaires, tenues…) a son propre tirage : couper une option ne change pas les autres. `--spoiler fichier.txt`
écrit tout ce qui a changé ; à garder hors du mod (il contient les noms des joueurs du jeu).

**Options** : voir le tableau anglais ci-dessus ; activées par défaut : techniques, Raimon compris (sauf ce qu'il sait
au niveau 1), adversaires (capitaines gardés), formations, tenues, boutiques, recrues, coûts de recrutement. Les
options « chaos » (toute technique partout, adversaires de n'importe quelle force, éléments au hasard, niveaux des
matchs ×0,7 à ×1,3, tenue de Raimon) sont coupées par défaut.

**Pourquoi le jeu reste faisable.**
- Techniques : seules les supertechniques à un joueur bougent, à l'intérieur d'un groupe de même type (tir,
  blocage, dribble, arrêt, talent) et de même palier de puissance, au même niveau d'apprentissage. Les techniques à
  plusieurs, celles qu'une autre technique demande à un partenaire et celles apprises par un événement (niveau 100)
  ne bougent pas. Les gardiens gardent des arrêts ; jamais deux fois la même technique chez un joueur. Les joueurs de
  Raimon gardent ce qu'ils savent au niveau 1 (scènes et matchs d'apprentissage du début).
- Adversaires : chaque joueur est remplacé par un joueur du même poste et de force proche (rang parmi les joueurs du
  poste, à un dixième près), pris parmi ceux qui jouent déjà dans une équipe du jeu. Le niveau, la règle, le terrain
  et le script du match ne changent pas : la courbe de difficulté reste celle du jeu. Le capitaine reste ; aucun
  joueur de Raimon ne passe chez l'adversaire.
- Formations : seulement les formations à 11 du jeu (« 4-4-2 »…), et seulement pour les équipes des matchs à 11.
- Tenues : celle d'une autre équipe, jamais celle de Raimon.
- Boutiques : un objet prend la place d'un objet du même genre (crampons, gants, manuels…) ; les clés et objets
  de l'histoire restent ; prix inchangés.
- Recrues : les joueurs recrutables échangent PV, PT et statistiques avec un autre du même poste ; coûts ×0,5 à
  ×1,5 (arrondis à 5), niveaux d'arrivée inchangés.

Vérifié en jeu (graine `hello`, options par défaut, cartouche française) : nouvelle partie avec le parcours de
`test_ie2_match1.py` ; le jeu démarre, le mod est chargé, le premier match se joue contre les nouveaux joueurs
dans leur nouvelle tenue (au duel de 14:10, Mark affronte « Rocky » au lieu de « Docker »), puis l'histoire
continue dans la cour du collège comme sans le mod.

**Dans le launcher (étape suivante)** : une carte **Randomizer** dans la page **Mods** du jeu (Solo seulement) avec
le champ de graine (bouton 🎲 et bouton copier), les dix options principales avec une phrase d'aide chacune, une
section **Chaos** repliée avec un avertissement en jaune, un bouton **Générer** qui installe et active
`Randomizer <graine>` (et coupe un autre randomizer), un bouton « Voir le spoiler » replié, un badge sur la
sauvegarde et la graine dans la présence Discord ; tout en 6 langues.
