# L'interface en français (et dans les 6 langues)

Le launcher, le menu pause, les succès, les options de mods, l'application hôte Android et les README du moteur existent en **six langues** : anglais (`en`), **français** (`fr`), italien (`it`), japonais (`ja`), espagnol (`es`) et allemand (`de`). Le choix et sa raison sont dans la [décision 0003](https://github.com/NassCT/ie-recomp-projet/blob/main/docs/decisions/0003-interface-en-francais.md) et la parité 6 langues (`Q6=A`).

- Depuis le 2026-12-10, l'**anglais (`en`)** est la langue par défaut du menu pause pour toutes les versions (`[ui] language = en | fr | it | ja | es | de`). Le champ `"ui_language"` dans `config/<jeu>/dumps.json` choisit seulement la langue des commentaires écrits dans le fichier `.ini` (`fr` ou `en`).
- Le joueur change la langue dans le launcher (Paramètres › Général) ou dans le menu pause (page Général › « Langue »).
- Le texte du jeu lui-même (dialogues, menus du jeu) n'est pas concerné : il vient directement de la cartouche (les mods de traduction le modifient à part).

![Le launcher en français](images/launcher-fr-accueil.png)

![Les réglages en français](images/launcher-fr-reglages.png)

Les catalogues **italien**, **japonais**, **espagnol** et **allemand** (`runtime/ui/lang/it.tsv`, `ja.tsv`, `es.tsv`, `de.tsv`, 370 textes chacun) couvrent les autres langues du projet et accueillent volontiers la relecture de locuteurs natifs. `ui_lang.py` traite toutes les langues, ou une seule avec `--lang es`. La présentation du moteur existe dans les 6 langues (`README.md`, [`README.fr.md`](../../README.fr.md), [`README.it.md`](../lang/README.it.md), [`README.ja.md`](../lang/README.ja.md), [`README.es.md`](../lang/README.es.md) et [`README.de.md`](../lang/README.de.md)).

## Comment ça marche

Dans le code, chaque texte s'écrit `L("Play")`. Quand la langue est le français, `L` (dans `runtime/src/lang.cpp`) cherche la phrase anglaise dans le catalogue compilé `runtime/src/ui_lang_fr.h` et renvoie la traduction. Si la phrase n'y est pas, l'anglais s'affiche : il n'y a jamais de trou.

Le catalogue est rédigé dans `runtime/ui/lang/fr.tsv` : une ligne par texte, l'anglais, une tabulation, le français (et de même pour `it.tsv`, `ja.tsv`, `es.tsv` et `de.tsv`).

## Ajouter ou changer un texte

```bash
python3 tools/ui_lang.py update   # ajoute à fr.tsv les nouveaux textes du code (colonne française vide)
# ... traduire les lignes vides de runtime/ui/lang/fr.tsv ...
python3 tools/ui_lang.py gen      # régénère runtime/src/ui_lang_fr.h
python3 tools/ui_lang.py check    # tout est-il traduit ? (vérifié automatiquement dans le CI tests.yml)
```

Règles de traduction (voir aussi le [glossaire i18n du projet](https://github.com/NassCT/ie-recomp-projet/blob/main/docs/glossaire-i18n.md)) :
- **Registre** : tutoiement uniforme pour les nouvelles chaînes et les révisions du menu pause, du launcher et des guides joueur (ne pas mélanger « tu » et « vous » sur un même écran ; les chaînes historiques de `fr.tsv` sont harmonisées au fil des mises à jour).
- Garder les `%d`, `%s`, `%zu`… de l'anglais, dans le même ordre. Le test le vérifie, parce qu'une erreur peut faire planter le jeu.
- Beaucoup de textes sont des **morceaux** collés à un nom ou à un nombre (`"Could not read "` + chemin). Garder les espaces au début et à la fin. Seule différence permise : l'espace français avant `:` `;` `!` `?` (`" : un choix"` pour `": a choice"`).
- Un tableau dont les textes passent par `L()` au moment de l'exécution (par exemple les noms des boutons) porte le repère `// ui_lang: en=2` : l'outil y lit le 2ᵉ texte de chaque ligne.
- Une même phrase anglaise a une seule traduction. Exemples : « Start » (le bouton de la DS, et le bouton qui commence une partie) reste « Start » ; « Save » est traduit « Sauvegarder ».

## Ce qui n'est pas encore traduit

- Les textes qui ne passent pas par `L()` : certains réglages de mods tiers sans traduction dans `settings.json`, les journaux techniques (`NTR_LOG`, volontairement en anglais) et quelques textes identiques en français et en anglais (« Volume », « Launcher », « Mods »). Les commentaires du fichier `.ini` créé au premier lancement sont en français pour les cartouches françaises et en anglais pour les autres.
- L'écran du premier lancement utilise la police de secours de SDL, qui ne connaît que l'ASCII : les accents y sont retirés (`ascii_fold`). Les boîtes de dialogue, elles, gardent les accents.
