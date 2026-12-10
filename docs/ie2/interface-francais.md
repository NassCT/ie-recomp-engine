# L'interface en français

Le launcher, le menu pause et les messages du premier lancement existent en trois langues : anglais, portugais du Brésil (le projet de base) et **français**. Le choix et sa raison sont dans la [décision 0003](https://github.com/NassCT/ie-recomp-projet/blob/main/docs/decisions/0003-interface-en-francais.md).

- Le français est la langue par défaut d'IE2 (`"ui_language": "fr"` dans `config/ie2fr/dumps.json`).
- Le joueur la change dans le launcher (en bas à droite, « Language / Idioma / Langue ») ou dans le menu pause (Réglages > Launcher). C'est `[ui] language = en | pt | fr` dans le fichier de réglages.
- Le texte du jeu lui-même (dialogues, menus du jeu) n'est pas concerné : il est déjà en français dans la cartouche.

![Le launcher en français](images/launcher-fr-accueil.png)

![Les réglages en français](images/launcher-fr-reglages.png)

Le menu pause du jeu existe aussi en **italien** et en **japonais** (`runtime/ui/lang/it.tsv`, `ja.tsv`), les langues des cartouches d'Inazuma Eleven prises en charge : il démarre dans la langue de la cartouche (`ui_language` du dump) et se change dans sa page Général (« Langue »). Ces deux traductions attendent la relecture d'un locuteur natif. `ui_lang.py` traite toutes les langues, ou une seule avec `--lang it`.

## Comment ça marche

Dans le code, chaque texte s'écrit `L("Play")`. Quand la langue est le français, `L` (dans `runtime/src/lang.cpp`) cherche la phrase anglaise dans le catalogue compilé `runtime/src/ui_lang_fr.h` et renvoie la traduction. Si la phrase n'y est pas, l'anglais s'affiche : il n'y a jamais de trou.

Le catalogue est rédigé dans `runtime/ui/lang/fr.tsv` : une ligne par texte, l'anglais, une tabulation, le français.

## Ajouter ou changer un texte

```bash
python3 tools/ui_lang.py update   # ajoute à fr.tsv les nouveaux textes du code (colonne française vide)
# ... traduire les lignes vides de runtime/ui/lang/fr.tsv ...
python3 tools/ui_lang.py gen      # régénère runtime/src/ui_lang_fr.h
python3 tools/ui_lang.py check    # tout est-il traduit ? (c'est aussi un test)
```

Règles de traduction :
- **Vouvoiement** (« Choisissez le dump »), comme les jeux Nintendo en français.
- Garder les `%d`, `%s`, `%zu`… de l'anglais, dans le même ordre. Le test le vérifie, parce qu'une erreur peut faire planter le jeu.
- Beaucoup de textes sont des **morceaux** collés à un nom ou à un nombre (`"Could not read "` + chemin). Garder les espaces au début et à la fin. Seule différence permise : l'espace français avant `:` `;` `!` `?` (`" : un choix"` pour `": a choice"`).
- Un tableau dont les textes passent par `L()` au moment de l'exécution (par exemple les noms des boutons) porte le repère `// ui_lang: en=2` : l'outil y lit le 2ᵉ texte de chaque ligne.
- Une même phrase anglaise a une seule traduction. Exemples : « Start » (le bouton de la DS, et le bouton qui commence une partie) reste « Start » ; « Save » est traduit « Sauvegarder ».

## Ce qui n'est pas encore traduit

- Les textes qui ne passent pas par `L()` : les noms et descriptions des succès, les réglages des mods (`mod.ini`), les commentaires du fichier de réglages créé au premier lancement (en portugais), et quelques textes fixes (« Volume », « Launcher », « Mods », qui s'écrivent pareil).
- L'écran du premier lancement utilise la police de secours de SDL, qui ne connaît que l'ASCII : les accents y sont retirés (`ascii_fold`). Les boîtes de dialogue, elles, gardent les accents.
